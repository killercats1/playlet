// PS4 entry point: screen output, controller input, the system keyboard and the main loop.
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

#include "../../app/app.h"
#include "../../core/http.h"
#include "../../app/update.h"
#include "../../core/log.h"
#include "../../core/selfupdate.h"
#include "../../core/storage.h"
#include "../../core/thread.h"
#include "../../core/util.h"
#include "../../ui/parallel.h"
#include "player_ps4.h"
#include "sce.h"

static const int kWidth = 1920;
static const int kHeight = 1080;

// ---------------------------------------------------------------------------
// Text conversion for the system keyboard (it uses UTF-16)

static std::vector<uint16_t> ToUtf16(const std::string& s)
{
    std::vector<uint16_t> out;
    for (uint32_t cp : util::DecodeUtf8(s))
    {
        if (cp >= 0x10000)
        {
            cp -= 0x10000;
            out.push_back((uint16_t)(0xD800 + (cp >> 10)));
            out.push_back((uint16_t)(0xDC00 + (cp & 0x3FF)));
        }
        else
            out.push_back((uint16_t)cp);
    }
    out.push_back(0);
    return out;
}

static std::string FromUtf16(const uint16_t* s)
{
    std::string out;
    for (size_t i = 0; s[i]; i++)
    {
        uint32_t cp = s[i];
        if (cp >= 0xD800 && cp < 0xDC00 && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000)
        {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (s[i + 1] - 0xDC00);
            i++;
        }
        if (cp < 0x80)
            out += (char)cp;
        else if (cp < 0x800)
        {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------

class Ps4Platform : public Platform
{
public:
    int userId = 0;

    std::unique_ptr<Player> CreatePlayer() override { return CreatePs4Player(); }

    void StartKeyboard(const std::string& title, const std::string& initialText) override
    {
        keyboardOpen_ = false;
        if (!imeReady_)
        {
            int rc = sceSysmoduleLoadModule(SCE_SYSMODULE_IME_DIALOG);
            if (rc < 0)
                Log("keyboard: loading the module failed 0x%08X", rc);
            sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_COMMON_DIALOG);
            rc = sceCommonDialogInitialize();
            if (rc < 0)
                Log("keyboard: sceCommonDialogInitialize 0x%08X", rc);
            imeReady_ = true;
        }
        memset(text_, 0, sizeof(text_));
        std::vector<uint16_t> initial = ToUtf16(initialText);
        for (size_t i = 0; i < initial.size() && i < kMaxText; i++)
            text_[i] = initial[i];
        title_ = ToUtf16(title);

        SceImeDialogSetting setting;
        memset(&setting, 0, sizeof(setting));
        setting.userId = userId;
        setting.type = 0;
        setting.enterLabel = 2; // "Search"
        setting.maxTextLength = kMaxText;
        setting.inputTextBuffer = text_;
        setting.posx = kWidth / 2.0f;
        setting.posy = kHeight / 2.0f;
        setting.horizontalAlignment = 1; // centre
        setting.verticalAlignment = 1;
        setting.title = title_.data();
        int rc = sceImeDialogInit(&setting, nullptr);
        Log("keyboard: open -> 0x%08X", rc);
        keyboardOpen_ = rc >= 0;
        if (!keyboardOpen_)
            failed_ = true;
    }

    int PollKeyboard(std::string& text) override
    {
        if (failed_)
        {
            failed_ = false;
            return -1;
        }
        if (!keyboardOpen_)
            return -1;
        int status = sceImeDialogGetStatus();
        if (status == 1)
            return 0;
        SceImeDialogResult result;
        memset(&result, 0, sizeof(result));
        sceImeDialogGetResult(&result);
        sceImeDialogTerm();
        keyboardOpen_ = false;
        Log("keyboard: closed, status %d result %d", status, result.endstatus);
        if (status == 2 && result.endstatus == 0)
        {
            text = FromUtf16(text_);
            return 1;
        }
        return -1;
    }

    bool KeyboardOpen() const { return keyboardOpen_; }

    std::string AssetPath(const std::string& name) override { return "/app0/assets/" + name; }

private:
    static const uint32_t kMaxText = 120;
    uint16_t text_[kMaxText + 1];
    std::vector<uint16_t> title_;
    bool imeReady_ = false;
    bool keyboardOpen_ = false;
    bool failed_ = false;
};

// ---------------------------------------------------------------------------
// Screen output: two buffers in video memory, drawn into from a normal memory canvas

class Display
{
public:
    bool Init()
    {
        handle_ = sceVideoOutOpen(0xFF, 0, 0, nullptr);
        if (handle_ < 0)
        {
            Log("screen: sceVideoOutOpen failed 0x%08X", handle_);
            return false;
        }
        size_t frameSize = (size_t)kWidth * kHeight * 4;
        size_t align = 0x200000;
        frameBytes_ = (frameSize + align - 1) & ~(align - 1);
        size_t total = frameBytes_ * 2;
        off_t offset = 0;
        int rc = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, align, SCE_KERNEL_WC_GARLIC, &offset);
        if (rc < 0)
        {
            Log("screen: memory allocation failed 0x%08X", rc);
            return false;
        }
        void* mem = nullptr;
        rc = sceKernelMapDirectMemory(&mem, total, SCE_KERNEL_PROT_CPU_RW_GPU_RW, 0, offset, align);
        if (rc < 0)
        {
            Log("screen: mapping failed 0x%08X", rc);
            return false;
        }
        buffers_[0] = mem;
        buffers_[1] = (uint8_t*)mem + frameBytes_;
        memset(mem, 0, total);
        SceVideoOutBufferAttribute attr;
        memset(&attr, 0, sizeof(attr));
        sceVideoOutSetBufferAttribute(&attr, SCE_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB, 1, 0, kWidth, kHeight, kWidth);
        rc = sceVideoOutRegisterBuffers(handle_, 0, buffers_, 2, &attr);
        if (rc < 0)
        {
            Log("screen: register buffers failed 0x%08X", rc);
            return false;
        }
        sceVideoOutSetFlipRate(handle_, 0); // 60 Hz
        return true;
    }

    void Present(const uint32_t* pixels)
    {
        // wait until the previous flip is on screen, so the buffer we write is not shown
        for (int i = 0; i < 100 && sceVideoOutIsFlipPending(handle_) > 0; i++)
            sceKernelUsleep(1000);
        uint8_t* dst = (uint8_t*)buffers_[index_];
        const uint8_t* src = (const uint8_t*)pixels;
        size_t rowBytes = (size_t)kWidth * 4;
        parallel::For(kHeight, [&](int begin, int end) {
            memcpy(dst + begin * rowBytes, src + begin * rowBytes, (end - begin) * rowBytes);
        });
        sceVideoOutSubmitFlip(handle_, index_, 1 /* vsync */, ++frame_);
        index_ ^= 1;
    }

private:
    int handle_ = -1;
    void* buffers_[2] = {nullptr, nullptr};
    size_t frameBytes_ = 0;
    int index_ = 0;
    int64_t frame_ = 0;
};

// ---------------------------------------------------------------------------
// Controller with key repeat; the left stick works like the d-pad

class Pad
{
public:
    void Open(int userId)
    {
        userId_ = userId;
        handle_ = scePadOpen(userId, 0, 0, nullptr);
        Log("pad: open -> %d", handle_);
        lastTry_ = util::NowMs();
    }

    template <typename Fn>
    void Poll(Fn&& onButton)
    {
        int64_t now = util::NowMs();
        if (handle_ < 0)
        {
            if (now - lastTry_ > 2000)
                Open(userId_);
            return;
        }
        ScePadData data;
        memset(&data, 0, sizeof(data));
        if (scePadReadState(handle_, &data) < 0 || !data.connected)
        {
            held_ = 0;
            return;
        }
        uint32_t buttons = data.buttons;
        // stick → d-pad, with a generous dead zone
        if (data.leftStickY < 50)
            buttons |= SCE_PAD_BUTTON_UP;
        if (data.leftStickY > 205)
            buttons |= SCE_PAD_BUTTON_DOWN;
        if (data.leftStickX < 50)
            buttons |= SCE_PAD_BUTTON_LEFT;
        if (data.leftStickX > 205)
            buttons |= SCE_PAD_BUTTON_RIGHT;

        static const struct
        {
            uint32_t mask;
            Button button;
            bool repeats;
        } map[] = {
            {SCE_PAD_BUTTON_UP, Button::Up, true},
            {SCE_PAD_BUTTON_DOWN, Button::Down, true},
            {SCE_PAD_BUTTON_LEFT, Button::Left, true},
            {SCE_PAD_BUTTON_RIGHT, Button::Right, true},
            {SCE_PAD_BUTTON_CROSS, Button::Cross, false},
            {SCE_PAD_BUTTON_CIRCLE, Button::Circle, false},
            {SCE_PAD_BUTTON_SQUARE, Button::Square, false},
            {SCE_PAD_BUTTON_TRIANGLE, Button::Triangle, false},
            {SCE_PAD_BUTTON_L1, Button::L1, true},
            {SCE_PAD_BUTTON_R1, Button::R1, true},
            {SCE_PAD_BUTTON_L2, Button::L2, true},
            {SCE_PAD_BUTTON_R2, Button::R2, true},
            {SCE_PAD_BUTTON_OPTIONS, Button::Options, false},
            {SCE_PAD_BUTTON_TOUCH_PAD, Button::TouchPad, false},
        };
        for (const auto& m : map)
        {
            bool down = (buttons & m.mask) != 0;
            bool wasDown = (held_ & m.mask) != 0;
            if (down && !wasDown)
            {
                onButton(m.button);
                repeatAt_[&m - map] = now + 400;
            }
            else if (down && m.repeats && now >= repeatAt_[&m - map])
            {
                onButton(m.button);
                repeatAt_[&m - map] = now + 90;
            }
        }
        held_ = buttons;
    }

    void Reset() { held_ = 0xFFFFFFFF; } // ignore whatever is held until it is released

private:
    int handle_ = -1;
    int userId_ = 0;
    int64_t lastTry_ = 0;
    uint32_t held_ = 0;
    int64_t repeatAt_[16] = {};
};

// ---------------------------------------------------------------------------

// Set when this code is the downloaded copy, run by the installed app (see main below).
static bool g_downloaded = false;

static void Run()
{
    storage::SetDataDir("/data/playlet-ps4");
    storage::MakeDirs("/data/playlet-ps4");
    LogInit(storage::PathFor("log.txt"));
    Log("Playlet for PS4 %s starting%s", PLAYLET_PS4_VERSION, g_downloaded ? " (downloaded update)" : "");

    SceUserServiceInitializeParams params = {0x2FF};
    sceUserServiceInitialize(&params);
    int userId = 0;
    sceUserServiceGetInitialUser(&userId);
    Log("user %d", userId);

    scePadInit();
    Pad pad;
    pad.Open(userId);

    if (!HttpInit())
        Log("network did not start; online features will fail");
    Ps4PlayerInit(userId);
    parallel::Init(3);

    Display screen;
    if (!screen.Init())
    {
        Log("no screen output, giving up");
        sceSystemServiceHideSplashScreen();
        for (;;)
            sceKernelUsleep(1000000);
    }

    Ps4Platform platform;
    platform.userId = userId;
    App app(&platform, kWidth, kHeight);
    std::vector<uint32_t> pixels((size_t)kWidth * kHeight, 0xFF0F0F13);
    Canvas canvas(pixels.data(), kWidth, kHeight, kWidth);
    if (!app.Init())
    {
        Log("app init failed (fonts missing?)");
        sceSystemServiceHideSplashScreen();
        for (;;)
        {
            screen.Present(pixels.data());
            sceKernelUsleep(100000);
        }
    }

    bool first = true;
    int64_t startedAt = util::NowMs();
    bool confirmed = !g_downloaded;
    bool keyboardWasOpen = false;
    int64_t statsFrom = util::NowMs();
    int frames = 0;
    double drawMs = 0;
    for (;;)
    {
        int64_t now = util::NowMs();
        if (platform.KeyboardOpen())
            keyboardWasOpen = true;
        else
        {
            if (keyboardWasOpen)
            {
                pad.Reset(); // don't let the button that closed the keyboard act again
                keyboardWasOpen = false;
            }
            pad.Poll([&](Button b) { app.OnButton(b); });
        }

        if (app.Update(now) || first)
        {
            int64_t t0 = util::NowMs();
            app.Draw(canvas);
            drawMs += util::NowMs() - t0;
            frames++;
            screen.Present(pixels.data());
            if (first)
            {
                sceSystemServiceHideSplashScreen();
                first = false;
            }
        }
        else
        {
            sceKernelUsleep(8000);
        }

        if (!confirmed && now - startedAt > 8000)
        {
            // got this far, so this downloaded version works: keep using it
            remove((selfupdate::Folder() + "/starting").c_str());
            confirmed = true;
            Log("downloaded update %s is working", PLAYLET_PS4_VERSION);
        }

        if (now - statsFrom > 30000)
        {
            if (frames)
                Log("stats: %d frames in 30 s, %.1f ms average draw", frames, drawMs / frames);
            statsFrom = now;
            frames = 0;
            drawMs = 0;
        }
    }
}

static int RunOnThread()
{
    // run everything on a thread with a known, roomy stack
    sys::Thread app;
    if (!app.Start(Run, 4 * 1024 * 1024))
        Run();
    app.Join();
    return 0;
}

// The entry point when this code runs as a downloaded update (playlet.prx).
extern "C" __attribute__((visibility("default"))) int playlet_module_main()
{
    g_downloaded = true;
    return RunOnThread();
}

// Runs the downloaded update when there's a newer one that hasn't failed. Returns false to
// run the installed code instead.
static bool RunDownloadedUpdate()
{
    storage::SetDataDir("/data/playlet-ps4");
    std::string version = selfupdate::InstalledVersion();
    if (version.empty())
        return false;
    LogInit(storage::PathFor("log.txt"));
    if (update::Compare(version, PLAYLET_PS4_VERSION) <= 0)
    {
        Log("launcher: installed %s is as new as the downloaded %s; removing that", PLAYLET_PS4_VERSION, version.c_str());
        selfupdate::RemoveDownloaded();
        return false;
    }
    std::string folder = selfupdate::Folder();
    std::string marker;
    if (storage::ReadFile(folder + "/starting", marker))
    {
        Log("launcher: downloaded %s didn't start last time; using the installed %s", version.c_str(), PLAYLET_PS4_VERSION);
        selfupdate::MarkBad(version);
        selfupdate::RemoveDownloaded();
        return false;
    }
    storage::WriteFile(folder + "/starting", version + "\n");
    std::string path = folder + "/playlet.prx";
    int handle = (int)sceKernelLoadStartModule(path.c_str(), 0, nullptr, 0, nullptr, nullptr);
    int (*entry)() = nullptr;
    if (handle < 0 || sceKernelDlsym(handle, "playlet_module_main", (void**)&entry) != 0 || !entry)
    {
        Log("launcher: couldn't load the downloaded %s (0x%08X); using the installed %s", version.c_str(), (unsigned)handle,
            PLAYLET_PS4_VERSION);
        selfupdate::MarkBad(version);
        selfupdate::RemoveDownloaded();
        return false;
    }
    Log("launcher: running the downloaded %s", version.c_str());
    entry();
    return true;
}

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (RunDownloadedUpdate())
        return 0;
    return RunOnThread();
}
