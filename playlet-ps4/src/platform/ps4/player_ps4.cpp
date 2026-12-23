// Video playback on the PS4 with the system's AvPlayer (hardware H.264/AAC decoding).
//
// AvPlayer reads the file through our own callbacks, which fetch it from YouTube's
// servers in 1 MB pieces with HTTP range requests and read ahead in the background.
//
//  - 360p: one file with video and audio, one AvPlayer.
//  - 720p/1080p: YouTube only offers those as separate video and audio files, so two
//    AvPlayers run side by side and the audio one is nudged back in step if it drifts.
//  - Live: the HLS playlist URL is handed to AvPlayer directly.
//
// Decoded audio comes back as PCM which we resample to 48 kHz and send to the speakers
// ourselves; decoded video comes back as NV12 frames which the UI converts and draws.
#include "player_ps4.h"

#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unistd.h>
#include <vector>

#include "../../core/http.h"
#include "../../core/log.h"
#include "../../core/storage.h"
#include "../../core/thread.h"
#include "../../core/util.h"
#include "sce.h"

// ---------------------------------------------------------------------------
// Memory for AvPlayer

static void* AvAllocate(void*, uint32_t alignment, uint32_t size)
{
    if (alignment < 16)
        alignment = 16;
    // over-allocate and keep the original pointer just before the aligned block
    uint8_t* raw = (uint8_t*)malloc((size_t)size + alignment + sizeof(void*));
    if (!raw)
    {
        Log("avplayer: out of memory (%u bytes)", size);
        return nullptr;
    }
    uintptr_t start = (uintptr_t)(raw + sizeof(void*));
    uintptr_t aligned = (start + alignment - 1) & ~(uintptr_t)(alignment - 1);
    ((void**)aligned)[-1] = raw;
    return (void*)aligned;
}

static void AvDeallocate(void*, void* mem)
{
    if (mem)
        free(((void**)mem)[-1]);
}

struct DirectBlock
{
    off_t offset;
    size_t size;
};
static std::mutex g_textureMutex;
static std::map<void*, DirectBlock> g_textures;
// Decoded frames are read by the CPU, so cached memory is the fast choice. If the
// picture comes out corrupted on some firmware, creating an empty file named
// /data/playlet-ps4/use-garlic switches to GPU-style memory instead.
static int g_textureMemoryType = SCE_KERNEL_WB_ONION;

static void* AvAllocateTexture(void*, uint32_t alignment, uint32_t size)
{
    size_t align = alignment < 0x10000 ? 0x10000 : alignment;
    size_t len = ((size_t)size + 0xFFFF) & ~(size_t)0xFFFF;
    off_t offset = 0;
    int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), len, align, g_textureMemoryType, &offset);
    if (rc < 0)
    {
        Log("avplayer: direct memory allocation of %u bytes failed 0x%08X", size, rc);
        return nullptr;
    }
    void* addr = nullptr;
    rc = sceKernelMapDirectMemory(&addr, len, SCE_KERNEL_PROT_CPU_RW_GPU_RW, 0, offset, align);
    if (rc < 0)
    {
        Log("avplayer: mapping %u bytes failed 0x%08X", size, rc);
        sceKernelReleaseDirectMemory(offset, len);
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_textureMutex);
    g_textures[addr] = {offset, len};
    return addr;
}

static void AvDeallocateTexture(void*, void* mem)
{
    if (!mem)
        return;
    DirectBlock block;
    {
        std::lock_guard<std::mutex> lock(g_textureMutex);
        auto it = g_textures.find(mem);
        if (it == g_textures.end())
            return;
        block = it->second;
        g_textures.erase(it);
    }
    sceKernelMunmap(mem, block.size);
    sceKernelReleaseDirectMemory(block.offset, block.size);
}

// ---------------------------------------------------------------------------
// Reading a file over HTTP in 1 MB blocks with read-ahead

class RangeReader
{
public:
    RangeReader(const std::string& url, int64_t length, const char* name) : s_(std::make_shared<State>())
    {
        s_->url = url;
        s_->size = length;
        s_->name = name;
        for (int i = 0; i < 2; i++)
        {
            std::shared_ptr<State> s = s_;
            sys::Spawn([s] { Worker(s); });
        }
    }
    ~RangeReader()
    {
        // workers may be inside a network request; let them finish on their own
        std::lock_guard<std::mutex> lock(s_->m);
        s_->stop = true;
        s_->cv.notify_all();
    }

    // Finds the total size if it wasn't known. Returns false on failure.
    bool Open()
    {
        if (s_->size > 0)
            return true;
        HttpRequest req;
        req.url = s_->url;
        req.headers = {{"Range", "bytes=0-0"}};
        HttpResponse res = HttpFetch(req);
        int64_t total = ContentRangeTotal(res.contentRange);
        if (total <= 0)
        {
            Log("%s: could not get the file size (status %d %s)", s_->name, res.status, res.error.c_str());
            std::lock_guard<std::mutex> lock(s_->m);
            s_->error = res.error.empty() ? "The video server answered " + std::to_string(res.status) : res.error;
            return false;
        }
        std::lock_guard<std::mutex> lock(s_->m);
        s_->size = total;
        return true;
    }

    uint64_t Size() const { return (uint64_t)s_->size; }
    std::string Error()
    {
        std::lock_guard<std::mutex> lock(s_->m);
        return s_->error;
    }

    int Read(uint8_t* buf, uint64_t pos, uint32_t len)
    {
        State& s = *s_;
        if ((int64_t)pos >= s.size)
            return 0;
        if ((int64_t)(pos + len) > s.size)
            len = (uint32_t)(s.size - pos);
        uint32_t done = 0;
        std::unique_lock<std::mutex> lock(s.m);
        while (done < len)
        {
            int64_t at = (int64_t)pos + done;
            int64_t index = at / kBlock;
            s.reading = index;
            s.cv.notify_all();
            auto it = s.blocks.find(index);
            while (it == s.blocks.end())
            {
                if (s.failed.count(index))
                {
                    s.failed.erase(index);
                    return done > 0 ? (int)done : -1;
                }
                s.demand = index;
                s.cv.notify_all();
                s.cv.wait_for(lock, std::chrono::milliseconds(200));
                if (s.stop)
                    return -1;
                it = s.blocks.find(index);
            }
            std::shared_ptr<std::string> block = it->second;
            int64_t offset = at - index * kBlock;
            uint32_t n = (uint32_t)std::min<int64_t>((int64_t)block->size() - offset, len - done);
            if (n == 0)
                return done > 0 ? (int)done : -1;
            memcpy(buf + done, block->data() + offset, n);
            done += n;
        }
        return (int)done;
    }

private:
    static const int64_t kBlock = 1024 * 1024;
    static const int kReadAhead = 6;  // blocks fetched ahead of the reading position
    static const int kMaxBlocks = 12; // kept in memory per file

    struct State
    {
        std::string url;
        const char* name = "";
        int64_t size = 0;
        std::mutex m;
        std::condition_variable cv;
        std::map<int64_t, std::shared_ptr<std::string>> blocks;
        std::set<int64_t> inflight;
        std::set<int64_t> failed;
        int64_t reading = 0;
        int64_t demand = -1;
        std::string error;
        bool stop = false;
    };
    std::shared_ptr<State> s_;

    // Picks the next block to fetch, or -1. Called with the lock held.
    static int64_t NextJob(State& s)
    {
        int64_t blocks = (s.size + kBlock - 1) / kBlock;
        if (s.demand >= 0 && !s.blocks.count(s.demand) && !s.inflight.count(s.demand))
            return s.demand;
        for (int64_t i = s.reading; i < s.reading + kReadAhead && i < blocks; i++)
            if (!s.blocks.count(i) && !s.inflight.count(i) && !s.failed.count(i))
                return i;
        return -1;
    }

    static void Evict(State& s)
    {
        while ((int)s.blocks.size() > kMaxBlocks)
        {
            // drop the block furthest from where playback is reading (behind counts double)
            auto worst = s.blocks.end();
            int64_t worstScore = -1;
            for (auto it = s.blocks.begin(); it != s.blocks.end(); ++it)
            {
                int64_t d = it->first - s.reading;
                int64_t score = d < 0 ? -d * 2 : d;
                if (score > worstScore)
                {
                    worstScore = score;
                    worst = it;
                }
            }
            if (worst == s.blocks.end() || worstScore == 0)
                break;
            s.blocks.erase(worst);
        }
    }

    static void Worker(std::shared_ptr<State> sp)
    {
        State& s = *sp;
        std::unique_lock<std::mutex> lock(s.m);
        while (!s.stop)
        {
            int64_t index = s.size > 0 ? NextJob(s) : -1;
            if (index < 0)
            {
                s.cv.wait_for(lock, std::chrono::milliseconds(500));
                continue;
            }
            s.inflight.insert(index);
            int64_t from = index * kBlock;
            int64_t to = std::min(from + kBlock, s.size) - 1;
            std::string url = s.url;
            lock.unlock();

            std::shared_ptr<std::string> data;
            std::string error;
            for (int attempt = 0; attempt < 3 && !data; attempt++)
            {
                HttpRequest req;
                req.url = url;
                req.headers = {{"Range", "bytes=" + std::to_string(from) + "-" + std::to_string(to)}};
                req.timeoutSeconds = 20;
                int64_t t0 = util::NowMs();
                HttpResponse res = HttpFetch(req);
                if ((res.status == 206 || res.status == 200) && (int64_t)res.body.size() >= to - from + 1)
                {
                    if (res.status == 200 && from > 0)
                        res.body = res.body.substr(from, to - from + 1); // server ignored the range
                    else
                        res.body.resize(to - from + 1);
                    data = std::make_shared<std::string>(std::move(res.body));
                    if (index < 2 || index % 16 == 0)
                        Log("%s: block %lld in %lld ms", s.name, (long long)index, (long long)(util::NowMs() - t0));
                }
                else
                {
                    error = res.error.empty() ? "The video server answered " + std::to_string(res.status) : res.error;
                    Log("%s: block %lld failed (%s), attempt %d", s.name, (long long)index, error.c_str(), attempt + 1);
                    sceKernelUsleep(300000 * (attempt + 1));
                }
            }

            lock.lock();
            s.inflight.erase(index);
            if (data)
            {
                s.blocks[index] = data;
                Evict(s);
            }
            else
            {
                s.failed.insert(index);
                s.error = error;
            }
            if (s.demand == index)
                s.demand = -1;
            s.cv.notify_all();
        }
    }
};

// ---------------------------------------------------------------------------
// Sound output (one port for the whole app)

static int g_audioPort = -1;
static int g_userId = 0;

void Ps4PlayerInit(int userId)
{
    g_userId = userId;
    if (access(storage::PathFor("use-garlic").c_str(), F_OK) == 0)
        g_textureMemoryType = SCE_KERNEL_WC_GARLIC;
    Log("player: frame memory type %d", g_textureMemoryType);
    int rc = sceSysmoduleLoadModule(SCE_SYSMODULE_AV_PLAYER);
    if (rc < 0)
        Log("player: loading the AvPlayer module failed 0x%08X", rc);
}

static bool OpenAudioPort()
{
    if (g_audioPort >= 0)
        return true;
    sceAudioOutInit();
    g_audioPort = sceAudioOutOpen(g_userId, SCE_AUDIO_OUT_PORT_TYPE_MAIN, 0, 1024, 48000, SCE_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    if (g_audioPort < 0)
    {
        Log("audio: sceAudioOutOpen failed 0x%08X", g_audioPort);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// One AvPlayer instance

struct AvInstance
{
    const char* name = "";
    SceAvPlayerHandle handle = nullptr;
    std::unique_ptr<RangeReader> reader;
    std::atomic<int> state{0};
    std::atomic<bool> ready{false};
    std::atomic<bool> playedOnce{false};
    std::atomic<bool> stopped{false};
    std::atomic<int> warnings{0};
    int64_t readyAt = 0;
    bool kicked = false;

    static int FileOpen(void* p, const char* filename)
    {
        AvInstance* self = (AvInstance*)p;
        bool ok = self->reader && self->reader->Open();
        Log("%s: open %s -> %s, %llu bytes", self->name, filename, ok ? "ok" : "failed", ok ? (unsigned long long)self->reader->Size() : 0ULL);
        return ok ? 0 : -1;
    }
    static int FileClose(void*) { return 0; }
    static int FileRead(void* p, uint8_t* buf, uint64_t pos, uint32_t len)
    {
        return ((AvInstance*)p)->reader->Read(buf, pos, len);
    }
    static uint64_t FileSize(void* p) { return ((AvInstance*)p)->reader->Size(); }

    static void Event(void* p, int32_t id, int32_t source, void* data)
    {
        AvInstance* self = (AvInstance*)p;
        switch (id)
        {
        case SCE_AVPLAYER_STATE_READY:
            self->ready = true;
            break;
        case SCE_AVPLAYER_STATE_PLAY:
            self->playedOnce = true;
            break;
        case SCE_AVPLAYER_STATE_STOP:
            self->stopped = true;
            break;
        case SCE_AVPLAYER_WARNING_ID:
            self->warnings++;
            break;
        default:
            break;
        }
        if (id != SCE_AVPLAYER_TIMED_TEXT_DELIVERY)
        {
            self->state = id;
            Log("%s: event 0x%x (source %d)", self->name, id, source);
        }
    }

    bool Create(const std::string& url, int64_t length, bool hls)
    {
        SceAvPlayerInitData init;
        memset(&init, 0, sizeof(init));
        init.memoryReplacement.objectPointer = this;
        init.memoryReplacement.allocate = AvAllocate;
        init.memoryReplacement.deallocate = AvDeallocate;
        init.memoryReplacement.allocateTexture = AvAllocateTexture;
        init.memoryReplacement.deallocateTexture = AvDeallocateTexture;
        if (!hls)
        {
            reader.reset(new RangeReader(url, length, name));
            init.fileReplacement.objectPointer = this;
            init.fileReplacement.open = FileOpen;
            init.fileReplacement.close = FileClose;
            init.fileReplacement.readOffset = FileRead;
            init.fileReplacement.size = FileSize;
        }
        init.eventReplacement.objectPointer = this;
        init.eventReplacement.eventCallback = Event;
        init.debugLevel = 0;
        init.basePriority = 0;
        init.numOutputVideoFrameBuffers = 0; // library default
        init.autoStart = true;
        init.defaultLanguage = "en";
        handle = sceAvPlayerInit(&init);
        if (!handle)
        {
            Log("%s: sceAvPlayerInit failed", name);
            return false;
        }
        // with our own file reader the name is only used to recognise the container
        std::string source = hls ? url : std::string("playlet_") + name + ".mp4";
        int rc = sceAvPlayerAddSource(handle, source.c_str());
        Log("%s: add source -> 0x%08X", name, rc);
        return rc >= 0;
    }

    // If the source is ready but nothing started (autoStart ignored), start it by hand.
    void Kick()
    {
        if (!handle || !ready || playedOnce || kicked)
            return;
        if (readyAt == 0)
            readyAt = util::NowMs();
        if (util::NowMs() - readyAt < 2000)
            return;
        kicked = true;
        int count = sceAvPlayerStreamCount(handle);
        Log("%s: not started by itself; %d streams, starting by hand", name, count);
        for (int i = 0; i < count; i++)
        {
            SceAvPlayerStreamInfo info;
            memset(&info, 0, sizeof(info));
            sceAvPlayerGetStreamInfo(handle, i, &info);
            int rc = sceAvPlayerEnableStream(handle, i);
            Log("%s: stream %d type %u duration %llu -> enable 0x%08X", name, i, info.type, (unsigned long long)info.duration, rc);
        }
        Log("%s: start -> 0x%08X", name, sceAvPlayerStart(handle));
    }

    void Close()
    {
        if (handle)
        {
            sceAvPlayerStop(handle);
            sceAvPlayerClose(handle);
            handle = nullptr;
        }
        reader.reset();
        state = 0;
        ready = false;
        playedOnce = false;
        stopped = false;
        readyAt = 0;
        kicked = false;
    }
};

// ---------------------------------------------------------------------------

class Ps4Player : public Player
{
public:
    ~Ps4Player() override { Shutdown(); }

    void Shutdown()
    {
        stopAudio_ = true;
        audioThread_.Join();
        video_.Close();
        audio_.Close();
    }

    void Open(const PlaySource& src) override
    {
        source_ = src;
        stopAudio_ = false;
        state_ = State::Loading;
        error_.clear();
        jumped_ = false;
        seekTarget_ = -1;
        split_ = false;
        openedAt_ = util::NowMs();
        video_.name = "video";
        audio_.name = "audio";
        bool ok;
        if (!src.videoUrl.empty())
        {
            split_ = true;
            Log("player: separate video (%lld bytes) and audio (%lld bytes)", (long long)src.videoLength, (long long)src.audioLength);
            ok = video_.Create(src.videoUrl, src.videoLength, false) && audio_.Create(src.audioUrl, src.audioLength, false);
        }
        else
        {
            Log("player: single file (%lld bytes)%s", (long long)src.muxedLength, src.hls ? ", live" : "");
            video_.name = "av";
            ok = video_.Create(src.muxedUrl, src.muxedLength, src.hls);
        }
        if (!ok)
        {
            Fail("The video player could not open this video.");
            return;
        }
        if (OpenAudioPort())
            audioThread_.Start([this] { AudioLoop(); });
    }

    void Update() override
    {
        if (state_ == State::Error || state_ == State::Ended)
            return;
        video_.Kick();
        if (split_)
            audio_.Kick();

        std::string readError = ReaderError();
        if (!readError.empty() && !video_.playedOnce)
        {
            Fail("Couldn't load the video: " + readError);
            return;
        }

        if (!video_.playedOnce)
        {
            if (util::NowMs() - openedAt_ > 45000)
                Fail("The video took too long to start.");
            return;
        }

        if (!jumped_)
        {
            jumped_ = true;
            if (source_.startMs > 0)
                SeekAll(source_.startMs);
            if (pendingSpeed_ != 100)
            {
                int s = pendingSpeed_;
                pendingSpeed_ = 100;
                SetSpeed(s);
            }
        }

        int vs = video_.state;
        if (video_.stopped || (video_.handle && !sceAvPlayerIsActive(video_.handle)))
        {
            Log("player: finished");
            state_ = State::Ended;
            return;
        }
        if (state_ != State::Paused)
            state_ = vs == SCE_AVPLAYER_STATE_BUFFERING ? State::Buffering : State::Playing;

        if (split_ && state_ == State::Playing)
            KeepInStep();
    }

    State GetState() const override { return state_; }
    std::string GetError() const override { return error_; }

    int64_t PositionMs() override
    {
        if (seekTarget_ >= 0)
        {
            // AvPlayer reports the old time for a moment after a jump
            if (util::NowMs() - seekAt_ < 1500)
                return seekTarget_;
            seekTarget_ = -1;
        }
        if (!video_.handle || !video_.playedOnce)
            return source_.startMs;
        return (int64_t)sceAvPlayerCurrentTime(video_.handle);
    }

    void Pause() override
    {
        if (state_ != State::Playing && state_ != State::Buffering)
            return;
        if (video_.handle)
            sceAvPlayerPause(video_.handle);
        if (audio_.handle)
            sceAvPlayerPause(audio_.handle);
        state_ = State::Paused;
    }

    void Resume() override
    {
        if (state_ != State::Paused)
            return;
        if (video_.handle)
            sceAvPlayerResume(video_.handle);
        if (audio_.handle)
            sceAvPlayerResume(audio_.handle);
        state_ = State::Playing;
    }

    void Seek(int64_t ms) override
    {
        if (ms < 0)
            ms = 0;
        if (!video_.playedOnce)
        {
            source_.startMs = ms;
            return;
        }
        if (state_ == State::Ended)
        {
            // the decoder has shut down at the end; start it again from the new place
            PlaySource again = source_;
            again.startMs = ms;
            Shutdown();
            Open(again);
            return;
        }
        SeekAll(ms);
    }

    void SetMuted(bool muted) override { muted_ = muted; }

    // AvPlayer's trick play. The sound is ours to play (AudioLoop), so it is consumed at the
    // same speed to stay with the picture: faster sounds higher, like a tape played fast.
    bool SetSpeed(int percent) override
    {
        if (!video_.handle || !video_.playedOnce)
        {
            pendingSpeed_ = percent;
            return true;
        }
        int r = sceAvPlayerSetTrickSpeed(video_.handle, percent);
        if (r >= 0 && audio_.handle)
            r = sceAvPlayerSetTrickSpeed(audio_.handle, percent);
        Log("player: speed %d%% -> 0x%08X", percent, r);
        if (r < 0)
        {
            sceAvPlayerSetTrickSpeed(video_.handle, 100);
            if (audio_.handle)
                sceAvPlayerSetTrickSpeed(audio_.handle, 100);
            speed_ = 100;
            return percent == 100;
        }
        speed_ = percent;
        return true;
    }

    bool NextFrame(VideoFrame& out) override
    {
        if (!video_.handle || !video_.playedOnce)
            return false;
        SceAvPlayerFrameInfoEx info;
        memset(&info, 0, sizeof(info));
        if (!sceAvPlayerGetVideoDataEx(video_.handle, &info) || !info.pData)
            return false;
        const SceAvPlayerVideoEx& v = info.details.video;
        if (!loggedFrame_)
        {
            loggedFrame_ = true;
            Log("video frame: %ux%u pitch %u crop l%u r%u t%u b%u luma %u-bit range %s", v.width, v.height, v.pitch, v.cropLeftOffset, v.cropRightOffset, v.cropTopOffset, v.cropBottomOffset, v.lumaBitDepth, v.videoFullRangeFlag ? "full" : "limited");
        }
        if (v.width == 0 || v.height == 0)
            return false;
        uint32_t pitch = v.pitch >= v.width ? v.pitch : v.width;
        uint32_t left = v.cropLeftOffset, right = v.cropRightOffset, top = v.cropTopOffset, bottom = v.cropBottomOffset;
        if (left + right >= v.width || top + bottom >= v.height)
            left = right = top = bottom = 0;
        left &= ~1u;
        top &= ~1u;
        const uint8_t* base = (const uint8_t*)info.pData;
        out.y = base + (size_t)top * pitch + left;
        out.uv = base + (size_t)pitch * v.height + (size_t)(top / 2) * pitch + left;
        out.yPitch = (int)pitch;
        out.uvPitch = (int)pitch;
        out.width = (int)(v.width - left - right);
        out.height = (int)(v.height - top - bottom);
        return true;
    }

private:
    PlaySource source_;
    AvInstance video_;
    AvInstance audio_; // only used for 720p/1080p (separate audio file)
    bool split_ = false;
    std::atomic<State> state_{State::Loading};
    std::string error_;
    int64_t openedAt_ = 0;
    bool jumped_ = false;
    bool loggedFrame_ = false;
    int64_t seekTarget_ = -1, seekAt_ = 0;
    int64_t lastSync_ = 0, lastNudge_ = 0;
    std::atomic<bool> muted_{false};
    std::atomic<int> speed_{100};
    int pendingSpeed_ = 100;
    std::atomic<bool> stopAudio_{false};
    sys::Thread audioThread_;

    void Fail(const std::string& message)
    {
        Log("player error: %s", message.c_str());
        error_ = message;
        state_ = State::Error;
    }

    std::string ReaderError()
    {
        std::string e = video_.reader ? video_.reader->Error() : "";
        if (e.empty() && audio_.reader)
            e = audio_.reader->Error();
        return e;
    }

    void SeekAll(int64_t ms)
    {
        Log("player: jump to %lld ms", (long long)ms);
        if (video_.handle)
            sceAvPlayerJumpToTime(video_.handle, (uint64_t)ms);
        if (audio_.handle)
            sceAvPlayerJumpToTime(audio_.handle, (uint64_t)ms);
        seekTarget_ = ms;
        seekAt_ = util::NowMs();
        lastNudge_ = util::NowMs();
    }

    // Two separate players drift apart slowly; move the audio back in line when they do.
    void KeepInStep()
    {
        int64_t now = util::NowMs();
        if (now - lastSync_ < 1000 || now - lastNudge_ < 5000 || !audio_.handle || !audio_.playedOnce)
            return;
        lastSync_ = now;
        int64_t v = (int64_t)sceAvPlayerCurrentTime(video_.handle);
        int64_t a = (int64_t)sceAvPlayerCurrentTime(audio_.handle);
        if (std::llabs(v - a) > 250)
        {
            Log("player: audio %lld ms off, realigning", (long long)(a - v));
            sceAvPlayerJumpToTime(audio_.handle, (uint64_t)v);
            lastNudge_ = now;
        }
    }

    // Pulls decoded sound, converts it to 48 kHz stereo and plays it.
    void AudioLoop()
    {
        std::vector<int16_t> in;   // stereo frames waiting to be resampled
        double pos = 0;            // read position in `in`, in frames
        int16_t out[1024 * 2];
        int outFrames = 0;
        bool logged = false;
        while (!stopAudio_)
        {
            AvInstance& src = split_ ? audio_ : video_;
            SceAvPlayerFrameInfo info;
            memset(&info, 0, sizeof(info));
            if (!src.handle || !src.playedOnce || state_ == State::Paused || !sceAvPlayerGetAudioData(src.handle, &info) || !info.pData)
            {
                sceKernelUsleep(5000);
                continue;
            }
            const SceAvPlayerAudio& a = info.details.audio;
            int channels = a.channelCount ? a.channelCount : 2;
            int rate = a.sampleRate ? a.sampleRate : 48000;
            if (!logged)
            {
                logged = true;
                Log("audio: %d channels, %d Hz, %u bytes per packet", channels, rate, a.size);
            }
            size_t frames = a.size / (sizeof(int16_t) * channels);
            const int16_t* pcm = (const int16_t*)info.pData;
            for (size_t i = 0; i < frames; i++)
            {
                int16_t l = pcm[i * channels];
                int16_t r = channels > 1 ? pcm[i * channels + 1] : l;
                in.push_back(l);
                in.push_back(r);
            }
            double step = rate * (speed_ / 100.0) / 48000.0;
            size_t available = in.size() / 2;
            while (pos + 1 < available)
            {
                size_t i = (size_t)pos;
                double f = pos - i;
                for (int c = 0; c < 2; c++)
                {
                    double v = in[i * 2 + c] * (1 - f) + in[(i + 1) * 2 + c] * f;
                    out[outFrames * 2 + c] = muted_ ? 0 : (int16_t)v;
                }
                outFrames++;
                pos += step;
                if (outFrames == 1024)
                {
                    sceAudioOutOutput(g_audioPort, out); // waits until the previous block has played
                    outFrames = 0;
                }
            }
            size_t used = (size_t)pos;
            if (used > 0)
            {
                in.erase(in.begin(), in.begin() + used * 2);
                pos -= used;
            }
        }
    }
};

std::unique_ptr<Player> CreatePs4Player()
{
    return std::unique_ptr<Player>(new Ps4Player());
}
