#include <algorithm>
#include <cmath>

#include "../core/auth.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/util.h"
#include "remote.h"
#include "screens.h"
#include "tasks.h"
#include "thumbs.h"

namespace
{
std::string Compact(int64_t n)
{
    char buf[32];
    const char* suffix = "";
    double v = (double)n;
    if (n >= 1000000000)
    {
        v = n / 1e9;
        suffix = "B";
    }
    else if (n >= 1000000)
    {
        v = n / 1e6;
        suffix = "M";
    }
    else if (n >= 1000)
    {
        v = n / 1e3;
        suffix = "K";
    }
    if (*suffix == '\0')
        snprintf(buf, sizeof(buf), "%lld", (long long)n);
    else if (v >= 100 || v == (int64_t)v)
        snprintf(buf, sizeof(buf), "%lld%s", (long long)v, suffix);
    else
        snprintf(buf, sizeof(buf), "%.1f%s", v, suffix);
    return buf;
}

const char* Label(const std::string& category)
{
    const sponsorblock::Category* c = sponsorblock::FindCategory(category);
    return c ? c->label : "segment";
}
} // namespace

PlayerScreen::PlayerScreen(App* app, const yt::Video& video) : Screen(app), video_(video)
{
    layer_.Resize(app->width(), app->height());
}

PlayerScreen::~PlayerScreen()
{
    SaveResume();
    remote::ClearNowPlaying();
}

void PlayerScreen::Start()
{
    if (!video_.title.empty())
        library::AddToHistory(video_);
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::string id = video_.id;
    tasks::Run([weak, id] {
        yt::Stream stream = yt::GetStream(id);
        tasks::Post([weak, stream] {
            if (auto self = weak.lock())
                self->OpenStream(stream);
        });
    });
    tasks::Run([weak, id] {
        auto segments = sponsorblock::Fetch(id);
        tasks::Post([weak, segments] {
            if (auto self = weak.lock())
            {
                self->prompt_ = nullptr;
                self->segments_ = segments;
            }
        });
    });
    tasks::Run([weak, id] {
        yt::WatchInfo info = yt::Watch(id);
        ApplyDeArrow(info.related);
        tasks::Post([weak, info] {
            if (auto self = weak.lock())
            {
                self->watch_ = info;
                self->watchLoaded_ = true;
                self->related_ = info.related;
                // started from just an id (phone remote, a link): fill in the rest
                bool bare = self->video_.title.empty() || self->video_.author.empty();
                if (self->video_.title.empty())
                    self->video_.title = info.title;
                if (self->video_.author.empty())
                    self->video_.author = info.author;
                if (self->video_.channelId.empty())
                    self->video_.channelId = info.channelId;
                if (bare && !self->video_.title.empty())
                    library::AddToHistory(self->video_);
            }
        });
    });
    if (auth::SignedIn())
    {
        tasks::Run([weak, id] {
            yt::AccountState state = yt::GetAccountState(id);
            tasks::Post([weak, state] {
                if (auto self = weak.lock())
                    self->account_ = state;
            });
        });
    }
    if (library::GetSettings().showDislikes)
    {
        tasks::Run([weak, id] {
            yt::Votes votes = yt::GetVotes(id);
            tasks::Post([weak, votes] {
                if (auto self = weak.lock())
                    self->votes_ = votes;
            });
        });
    }
}

void PlayerScreen::OpenStream(const yt::Stream& stream)
{
    if (!stream.error.empty())
    {
        error_ = stream.error;
        Log("can't play %s: %s", video_.id.c_str(), error_.c_str());
        if (!auth::SignedIn() && (error_.find("Sign in") != std::string::npos || error_.find("sign in") != std::string::npos || error_.find("bot") != std::string::npos))
            error_ += "\n\nSigning in usually fixes this: press OPTIONS on the home screen, then Sign in.";
        return;
    }
    if (video_.title.empty())
        video_.title = stream.title;
    if (video_.author.empty())
        video_.author = stream.author;
    if (video_.channelId.empty())
        video_.channelId = stream.channelId;
    lengthMs_ = (int64_t)stream.lengthSeconds * 1000;

    PlaySource src;
    src.durationMs = lengthMs_;
    int quality = library::GetSettings().quality;
    if (stream.live && !stream.hlsUrl.empty())
    {
        src.muxedUrl = stream.hlsUrl;
        src.hls = true;
        qualityLabel_ = "Live";
    }
    else if (quality > 360 && !stream.adaptive.empty())
    {
        const yt::Format* video = nullptr;
        const yt::Format* audio = nullptr;
        for (const auto& f : stream.adaptive)
        {
            if (f.hasVideo && f.height <= quality && f.fps <= 30)
            {
                if (!video || f.height > video->height)
                    video = &f;
            }
            if (!f.hasVideo && f.hasAudio)
            {
                if (!audio || f.itag == 140)
                    audio = &f;
            }
        }
        if (video && audio)
        {
            src.videoUrl = video->url;
            src.videoLength = video->contentLength;
            src.audioUrl = audio->url;
            src.audioLength = audio->contentLength;
            qualityLabel_ = video->quality.empty() ? std::to_string(video->height) + "p" : video->quality;
        }
    }
    if (src.muxedUrl.empty() && src.videoUrl.empty())
    {
        if (!stream.muxed.empty())
        {
            src.muxedUrl = stream.muxed[0].url;
            src.muxedLength = stream.muxed[0].contentLength;
            qualityLabel_ = stream.muxed[0].quality.empty() ? "360p" : stream.muxed[0].quality;
        }
        else
        {
            error_ = "No stream this console can play was found for this video.";
            return;
        }
    }
    double resume = library::ResumePoint(video_.id);
    if (resume > 10 && (lengthMs_ == 0 || resume * 1000 < lengthMs_ - 20000))
    {
        src.startMs = (int64_t)(resume * 1000);
        app_->Toast("Resuming at " + util::FormatTime((int64_t)resume) + "  \xE2\x80\x94  \xE2\x96\xA1 menu has \"Play from the start\"");
    }
    Log("playing %s at %s (%s)", video_.id.c_str(), qualityLabel_.c_str(), src.muxedUrl.empty() ? "separate audio/video" : "single file");
    player_ = app_->platform()->CreatePlayer();
    player_->Open(src);
    started_ = true;
    ShowHud(5000);

    const library::Settings& settings = library::GetSettings();
    if (settings.speedPercent != 100 && !stream.live)
    {
        speed_ = settings.speedPercent;
        if (!player_->SetSpeed(speed_))
            speed_ = 100;
    }
    captionTracks_ = stream.captions;
    translations_ = stream.translations;
    if (settings.captions && !captionTracks_.empty())
    {
        // the chosen language, written by people if there is such a track, else auto-generated
        int pick = -1;
        auto lang = [](const std::string& code) { return code.substr(0, code.find('-')); };
        for (int pass = 0; pass < 2 && pick < 0; pass++)
            for (size_t i = 0; i < captionTracks_.size() && pick < 0; i++)
                if (lang(captionTracks_[i].languageCode) == lang(settings.captionLanguage) && captionTracks_[i].autoGenerated == (pass == 1))
                    pick = (int)i;
        std::string tlang = settings.translateTo;
        if (pick < 0)
        {
            // not in that language: the video's own track, translated into it
            pick = 0;
            for (size_t i = 0; i < captionTracks_.size(); i++)
                if (!captionTracks_[i].autoGenerated)
                {
                    pick = (int)i;
                    break;
                }
            if (tlang.empty())
                tlang = settings.captionLanguage;
        }
        if (lang(tlang) == lang(captionTracks_[pick].languageCode))
            tlang.clear();
        LoadCaptions(pick, tlang);
    }
}

void PlayerScreen::ShowHud(int64_t ms)
{
    hudUntil_ = app_->now() + ms;
}

void PlayerScreen::SaveResume()
{
    if (!started_ || video_.id.empty())
        return;
    double pos = positionMs_ / 1000.0;
    if (ended_ || pos < 10 || (lengthMs_ > 0 && positionMs_ > lengthMs_ - 30000))
        library::SetResumePoint(video_.id, 0);
    else
        library::SetResumePoint(video_.id, pos);
}

bool PlayerScreen::Handled(const std::string& uuid) const
{
    return std::find(handled_.begin(), handled_.end(), uuid) != handled_.end();
}

void PlayerScreen::CheckSegments()
{
    double pos = positionMs_ / 1000.0;
    const sponsorblock::Segment* prompt = nullptr;
    bool mute = false;
    for (const auto& seg : segments_)
    {
        sponsorblock::Mode mode = library::ModeFor(seg.category);
        if (mode == sponsorblock::Mode::Off)
            continue;
        if (seg.actionType == "full")
        {
            if (!fullLabelShown_)
            {
                fullLabelShown_ = true;
                app_->Toast(std::string("SponsorBlock: this whole video is marked as ") + Label(seg.category));
            }
            continue;
        }
        if (seg.actionType == "poi")
        {
            bool early = positionMs_ < 20000 || app_->now() < hudUntil_;
            if (!prompt && early && pos < seg.start - 2 && !Handled(seg.uuid))
                prompt = &seg;
            continue;
        }
        bool inside = pos >= seg.start && pos < seg.end - 0.3;
        if (!inside)
            continue;
        if (seg.actionType == "mute")
        {
            mute = true;
            continue;
        }
        if (Handled(seg.uuid))
            continue;
        if (mode == sponsorblock::Mode::Auto)
        {
            handled_.push_back(seg.uuid);
            lastSkip_ = {seg.start, seg.uuid, app_->now() + 6000};
            player_->Seek((int64_t)(seg.end * 1000));
            positionMs_ = (int64_t)(seg.end * 1000);
            app_->Toast(std::string("Skipped ") + Label(seg.category) + "  \xE2\x80\x94  \xE2\x96\xA1 to undo");
            Log("sponsorblock: skipped %s %.1f-%.1f", seg.category.c_str(), seg.start, seg.end);
            break;
        }
        prompt = &seg;
    }
    prompt_ = prompt;
    if (mute != muted_)
    {
        muted_ = mute;
        player_->SetMuted(mute);
    }
}

std::vector<yt::Video> PlayerScreen::UpNext() const
{
    std::vector<yt::Video> list(app_->queue().begin(), app_->queue().end());
    list.insert(list.end(), related_.begin(), related_.end());
    return list;
}

void PlayerScreen::PlayNext(size_t index)
{
    std::vector<yt::Video> list = UpNext();
    if (index >= list.size())
        return;
    yt::Video next = list[index];
    if (index < app_->queue().size())
        app_->RemoveFromQueue(index);
    // This screen is replaced; nothing may touch members after this call.
    app_->PlayVideo(next);
}

bool PlayerScreen::Update(int64_t nowMs)
{
    bool redraw = false;
    bool hud = nowMs < hudUntil_;
    if (hud != lastHud_)
    {
        lastHud_ = hud;
        redraw = true;
    }
    if (!player_)
        return redraw;

    player_->Update();
    VideoFrame frame;
    if (player_->NextFrame(frame))
    {
        layer_.Upload(frame);
        redraw = true;
    }
    Player::State state = player_->GetState();
    int64_t pos = player_->PositionMs();
    if (state == Player::State::Playing || pos > 0)
        positionMs_ = pos;
    std::string status;
    if (state == Player::State::Loading)
        status = "Loading\xE2\x80\xA6";
    else if (state == Player::State::Buffering)
        status = "Buffering\xE2\x80\xA6";
    if (status != status_)
    {
        status_ = status;
        redraw = true;
    }
    if (state == Player::State::Error && error_.empty())
    {
        error_ = player_->GetError();
        Log("player error: %s", error_.c_str());
        redraw = true;
    }
    const sponsorblock::Segment* oldPrompt = prompt_;
    if (state == Player::State::Playing || state == Player::State::Paused)
        CheckSegments();
    if (prompt_ != oldPrompt)
        redraw = true;

    if (state == Player::State::Ended && !ended_)
    {
        ended_ = true;
        library::SetResumePoint(video_.id, 0);
        if (!app_->queue().empty())
        {
            upNextOpen_ = true;
            upNextFocus_ = 0;
            autoplayAt_ = nowMs + 5000; // the queue plays even with autoplay off
        }
        else if (library::GetSettings().autoplay && !related_.empty())
        {
            upNextOpen_ = true;
            upNextFocus_ = 0;
            autoplayAt_ = nowMs + 8000;
        }
        redraw = true;
    }
    if (autoplayAt_ > 0)
    {
        if (nowMs >= autoplayAt_)
        {
            autoplayAt_ = 0;
            PlayNext((size_t)upNextFocus_);
            return true; // replaced
        }
        int64_t second = (autoplayAt_ - nowMs) / 1000;
        if (second != lastSecond_)
        {
            lastSecond_ = second;
            redraw = true;
        }
    }
    if (hud && state == Player::State::Playing)
        redraw = true; // moving progress bar
    std::string caption = ActiveCaption();
    if (caption != lastCaption_)
    {
        lastCaption_ = caption;
        redraw = true;
    }
    // "Jump to the most replayed part": offered near the start, like a highlight
    bool best = !prompt_ && watch_.bestMs > 30000 && positionMs_ < 25000 && !bestOffered_ && lengthMs_ > 0 &&
                (state == Player::State::Playing || state == Player::State::Paused);
    if (best != bestPrompt_)
    {
        bestPrompt_ = best;
        redraw = true;
    }
    if (nowMs - lastRemotePush_ > 1000)
    {
        lastRemotePush_ = nowMs;
        remote::SetNowPlaying(video_, positionMs_, lengthMs_, state == Player::State::Playing);
    }
    if (nowMs - lastResumeSave_ > 15000 && state == Player::State::Playing)
    {
        lastResumeSave_ = nowMs;
        SaveResume();
    }
    return redraw;
}

void PlayerScreen::OnButton(Button b)
{
    if (!error_.empty() || !player_)
    {
        if (b == Button::Circle)
            app_->Pop();
        else if (b == Button::Cross && !error_.empty() && !UpNext().empty())
            PlayNext(0);
        return;
    }
    if (panelOpen_)
    {
        switch (b)
        {
        case Button::Up:
            panelScroll_ = std::max(0.0f, panelScroll_ - 160);
            break;
        case Button::Down:
            panelScroll_ += 160;
            break;
        case Button::L1:
            panelScroll_ = std::max(0.0f, panelScroll_ - 800);
            break;
        case Button::R1:
            panelScroll_ += 800;
            break;
        case Button::Cross:
            if (player_->GetState() == Player::State::Paused)
                player_->Resume();
            else
                player_->Pause();
            break;
        case Button::Circle:
        case Button::Square:
        case Button::Left:
            panelOpen_ = false;
            break;
        default:
            break;
        }
        return;
    }
    if (upNextOpen_)
    {
        std::vector<yt::Video> list = UpNext();
        switch (b)
        {
        case Button::Left:
            if (upNextFocus_ > 0)
                upNextFocus_--;
            autoplayAt_ = 0;
            break;
        case Button::Right:
            if (upNextFocus_ + 1 < (int)list.size())
                upNextFocus_++;
            autoplayAt_ = 0;
            break;
        case Button::Cross:
            PlayNext((size_t)upNextFocus_);
            return;
        case Button::Square:
            if (upNextFocus_ < (int)list.size())
                app_->ShowVideoMenu(list[upNextFocus_], false);
            break;
        case Button::Circle:
        case Button::Up:
        case Button::Triangle:
            upNextOpen_ = false;
            autoplayAt_ = 0;
            if (ended_ && b == Button::Circle)
                app_->Pop();
            break;
        default:
            break;
        }
        return;
    }
    Player::State state = player_->GetState();
    switch (b)
    {
    case Button::Circle:
        SaveResume();
        app_->Pop();
        return;
    case Button::Cross:
        if (state == Player::State::Paused)
            player_->Resume();
        else if (state == Player::State::Playing || state == Player::State::Buffering)
            player_->Pause();
        ShowHud(state == Player::State::Paused ? 3000 : 600000);
        if (state == Player::State::Playing)
            SaveResume();
        break;
    case Button::Left:
    case Button::Right:
    case Button::L1:
    case Button::R1:
    {
        int64_t step = (b == Button::Left) ? -10000 : (b == Button::Right) ? 10000 : (b == Button::L1) ? -60000 : 60000;
        int64_t target = std::max<int64_t>(0, positionMs_ + step);
        if (lengthMs_ > 0)
            target = std::min(target, lengthMs_ - 1000);
        player_->Seek(target);
        positionMs_ = target;
        ShowHud();
        break;
    }
    case Button::L2:
    case Button::R2:
    {
        if (watch_.chapters.empty())
        {
            app_->Toast(watchLoaded_ ? "This video has no chapters" : "Still loading the chapters");
            break;
        }
        int current = CurrentChapter();
        int target = b == Button::R2 ? current + 1 : current - 1;
        // back once goes to the start of this chapter when we're a few seconds in
        if (b == Button::L2 && current >= 0 && positionMs_ - watch_.chapters[current].startMs > 3000)
            target = current;
        if (target < 0 || target >= (int)watch_.chapters.size())
            break;
        SeekTo(watch_.chapters[target].startMs, watch_.chapters[target].title);
        break;
    }
    case Button::Triangle:
        if (!prompt_ && bestPrompt_)
        {
            bestOffered_ = true;
            bestPrompt_ = false;
            SeekTo(watch_.bestMs, "Jumped to the most replayed part");
        }
        else if (prompt_)
        {
            const sponsorblock::Segment seg = *prompt_;
            handled_.push_back(seg.uuid);
            int64_t target = (int64_t)((seg.actionType == "poi" ? seg.start : seg.end) * 1000);
            player_->Seek(target);
            positionMs_ = target;
            prompt_ = nullptr;
            app_->Toast(seg.actionType == "poi" ? "Jumped to the highlight" : std::string("Skipped ") + Label(seg.category));
        }
        else
        {
            upNextOpen_ = true;
        }
        break;
    case Button::Square:
        if (app_->now() < lastSkip_.until)
        {
            player_->Seek((int64_t)(lastSkip_.from * 1000));
            positionMs_ = (int64_t)(lastSkip_.from * 1000);
            lastSkip_.until = 0;
            app_->Toast("Skip undone");
        }
        else
            ShowMoreMenu();
        break;
    case Button::Down:
        if (app_->now() < hudUntil_)
            upNextOpen_ = true;
        ShowHud();
        break;
    default:
        ShowHud();
        break;
    }
}

void PlayerScreen::Draw(Canvas& c)
{
    if (layer_.HasFrame())
    {
        layer_.Draw(c);
    }
    else
    {
        c.Clear(0xFF000000);
        auto backdrop = thumbs::Get(video_.id, 1280, 720);
        if (backdrop)
        {
            c.DrawImage(*backdrop, (c.width() - 1280) / 2, (c.height() - 720) / 2, 90);
        }
    }

    Font& font = app_->font();
    Font& bold = app_->bold();
    if (!error_.empty())
    {
        c.FillRect(0, 0, c.width(), c.height(), 0xC0000000);
        int w = 1100;
        auto lines = font.Wrap(error_, 30, w - 120, 8);
        int h = 240 + (int)lines.size() * 42;
        int x = (c.width() - w) / 2, y = (c.height() - h) / 2;
        c.FillRoundRect(x, y, w, h, 24, theme::Panel);
        bold.Draw(c, "Can't play this video", x + 60, y + 84, 38, theme::Text);
        for (size_t i = 0; i < lines.size(); i++)
            font.Draw(c, lines[i], x + 60, y + 150 + (int)i * 42, 30, theme::SubText);
        std::vector<std::pair<std::string, std::string>> hints = {{App::kCircle, "Back"}};
        if (!UpNext().empty())
            hints.insert(hints.begin(), {App::kCross, "Next video"});
        app_->DrawHints(c, x + w - 60, y + h - 44, hints);
        return;
    }

    if (!status_.empty())
    {
        int tw = bold.Measure(status_, 36);
        c.FillRoundRect((c.width() - tw) / 2 - 40, c.height() / 2 - 50, tw + 80, 80, 40, 0xC0000000);
        bold.Draw(c, status_, (c.width() - tw) / 2, c.height() / 2 + 3, 36, theme::Text);
    }

    bool hud = !upNextOpen_ && (app_->now() < hudUntil_ || (player_ && player_->GetState() == Player::State::Paused));
    DrawCaptions(c, hud || upNextOpen_);
    if (upNextOpen_)
        DrawUpNext(c);
    else if (hud)
        DrawHud(c);

    if ((prompt_ || bestPrompt_) && !upNextOpen_ && !panelOpen_)
    {
        std::string text = !prompt_ ? "Jump to the most replayed part" : prompt_->actionType == "poi" ? "Jump to highlight" : std::string("Skip ") + Label(prompt_->category);
        int w = 0;
        int tw = font.Measure(text, 26) + 40 + 52;
        int x = c.width() - 96 - tw, y = c.height() - 330;
        c.FillRoundRect(x - 20, y - 50, tw + 40, 70, 35, 0xE6202028);
        app_->DrawHint(c, x, y, App::kTriangle, text, &w);
    }
    if (panelOpen_)
        DrawPanel(c);
}

void PlayerScreen::DrawHud(Canvas& c)
{
    Font& font = app_->font();
    Font& bold = app_->bold();
    int w = c.width(), h = c.height();
    c.VerticalGradient(0, h - 460, w, 460, 0x00000000, 0xE8000000);
    c.VerticalGradient(0, 0, w, 160, 0xA0000000, 0x00000000);

    // room for the most replayed graph above the progress bar
    int lift = watch_.heat.size() >= 10 ? 64 : 0;
    bold.Draw(c, video_.title, 96, h - 250 - lift, 40, theme::Text, w - 192);
    std::string line = video_.author;
    if (!qualityLabel_.empty())
        line += "  \xE2\x80\xA2  " + qualityLabel_;
    if (library::GetSettings().showDislikes && votes_.likes >= 0)
        line += "  \xE2\x80\xA2  " + Compact(votes_.likes) + " likes  \xE2\x80\xA2  " + Compact(std::max<int64_t>(0, votes_.dislikes)) + " dislikes";
    if (!segments_.empty())
        line += "  \xE2\x80\xA2  SponsorBlock: " + std::to_string(segments_.size()) + " segment" + (segments_.size() == 1 ? "" : "s");
    font.Draw(c, line, 96, h - 198 - lift, 26, theme::SubText, w - 192);

    // progress bar with SponsorBlock segments, chapters and the most replayed graph
    int bx = 96, bw = w - 192, by = h - 150;
    DrawHeatmap(c, bx, by, bw);
    c.FillRoundRect(bx, by, bw, 10, 5, 0x66FFFFFF);
    if (lengthMs_ > 0)
    {
        for (const auto& seg : segments_)
        {
            if (seg.actionType == "full")
                continue;
            const sponsorblock::Category* cat = sponsorblock::FindCategory(seg.category);
            int sx = bx + (int)(bw * std::min(1.0, seg.start * 1000 / lengthMs_));
            int ex = bx + (int)(bw * std::min(1.0, seg.end * 1000 / lengthMs_));
            if (seg.actionType == "poi")
                ex = sx + 6;
            c.FillRect(sx, by, std::max(4, ex - sx), 10, cat ? cat->color : 0xFFFFFFFF);
        }
        for (size_t i = 1; i < watch_.chapters.size(); i++)
        {
            int cx = bx + (int)(bw * std::min(1.0, (double)watch_.chapters[i].startMs / lengthMs_));
            c.FillRect(cx - 2, by - 2, 4, 14, 0xFF000000);
        }
        int px = (int)(bw * std::min<double>(1.0, (double)positionMs_ / lengthMs_));
        c.FillRoundRect(bx, by, std::max(10, px), 10, 5, theme::Progress);
        c.FillCircle(bx + px, by + 5, 14, theme::Text);
    }
    std::string time = util::FormatTime(positionMs_ / 1000);
    if (lengthMs_ > 0)
        time += " / " + util::FormatTime(lengthMs_ / 1000);
    if (speed_ != 100)
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "  \xE2\x80\xA2  %.2gx", speed_ / 100.0);
        time += buf;
    }
    int chapter = CurrentChapter();
    if (chapter >= 0)
        time += "  \xE2\x80\xA2  " + watch_.chapters[chapter].title;

    bool paused = player_ && player_->GetState() == Player::State::Paused;
    std::vector<std::pair<std::string, std::string>> hints = {{App::kCross, paused ? "Play" : "Pause"}, {"\xE2\x97\x80\xE2\x96\xB6", "10s"}, {"L1 R1", "1 min"}};
    if (!watch_.chapters.empty())
        hints.push_back({"L2 R2", "Chapter"});
    hints.push_back({App::kTriangle, "Up next"});
    hints.push_back({App::kSquare, "More"});
    hints.push_back({App::kCircle, "Back"});
    int hintsX = app_->DrawHints(c, w - 96, h - 76, hints);
    font.Draw(c, time, bx, h - 80, 28, theme::Text, std::max(200, hintsX - bx - 40));

    if (paused)
    {
        int cx = w / 2, cy = h / 2 - 40;
        c.FillCircle(cx, cy, 70, 0xB0000000);
        c.FillTriangle(cx - 22, cy - 34, cx - 22, cy + 34, cx + 38, cy, theme::Text);
    }
}

void PlayerScreen::DrawUpNext(Canvas& c)
{
    Font& bold = app_->bold();
    int w = c.width(), h = c.height();
    c.VerticalGradient(0, h - 720, w, 200, 0x00000000, 0xC0000000);
    c.VerticalGradient(0, h - 520, w, 520, 0xC0000000, 0xF0000000);
    std::string title = "Up next";
    if (autoplayAt_ > 0)
        title += " in " + std::to_string((autoplayAt_ - app_->now()) / 1000 + 1) + "s";
    bold.Draw(c, title, 96, h - 470, 34, theme::Text);
    std::vector<yt::Video> list = UpNext();
    if (list.empty())
    {
        app_->font().Draw(c, "Loading\xE2\x80\xA6", 96, h - 300, 28, theme::SubText);
        return;
    }
    const int tw = 352, th = 198, gap = 36;
    int scroll = std::max(0, upNextFocus_ - 2) * (tw + gap);
    c.SetClip({0, h - 450, w, 450});
    size_t queued = app_->queue().size();
    for (int i = 0; i < (int)list.size(); i++)
    {
        int x = 96 + i * (tw + gap) - scroll;
        if (x > w || x + tw < 0)
            continue;
        app_->DrawTile(c, list[i], x, h - 420, tw, th, i == upNextFocus_);
        if (i < (int)queued)
        {
            c.FillRoundRect(x + 10, h - 410, 120, 34, 8, theme::Accent);
            app_->bold().Draw(c, "Queued", x + 22, h - 386, 20, 0xFF0A0A0A);
        }
    }
    c.ResetClip();
    app_->DrawHints(c, w - 96, h - 482, {{App::kCross, "Play"}, {App::kCircle, autoplayAt_ > 0 ? "Cancel" : "Close"}});
}
