// PlayerScreen: captions, speed, chapters, most replayed, account actions and the
// description / comments panel. (Playback itself is in player_screen.cpp.)
#include <algorithm>
#include <cmath>

#include "../core/auth.h"
#include "../core/library.h"
#include "../core/log.h"
#include "../core/util.h"
#include "screens.h"
#include "tasks.h"

namespace
{
const int kSpeeds[] = {50, 75, 100, 125, 150, 175, 200};

std::string SpeedText(int percent)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%.2gx", percent / 100.0);
    return buf;
}

std::string LanguageName(const std::vector<std::pair<std::string, std::string>>& list, const std::string& code)
{
    for (const auto& l : list)
        if (l.first == code)
            return l.second;
    return code;
}
} // namespace

int PlayerScreen::CurrentChapter() const
{
    int current = -1;
    for (size_t i = 0; i < watch_.chapters.size(); i++)
        if (watch_.chapters[i].startMs <= positionMs_ + 500)
            current = (int)i;
    return current;
}

void PlayerScreen::SeekTo(int64_t ms, const std::string& toast)
{
    if (!player_)
        return;
    if (lengthMs_ > 0)
        ms = std::min(ms, lengthMs_ - 1000);
    ms = std::max<int64_t>(0, ms);
    player_->Seek(ms);
    positionMs_ = ms;
    ShowHud();
    if (!toast.empty())
        app_->Toast(toast);
}

// ---- captions ----

void PlayerScreen::LoadCaptions(int track, const std::string& tlang)
{
    captionTrack_ = track;
    translateTo_ = tlang;
    cues_.clear();
    lastCaption_.clear();
    uint64_t load = ++captionLoad_;
    if (track < 0 || track >= (int)captionTracks_.size())
    {
        captionStatus_.clear();
        return;
    }
    captionStatus_ = "Loading captions\xE2\x80\xA6";
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    yt::CaptionTrack t = captionTracks_[track];
    tasks::Run([weak, t, tlang, load] {
        std::string error;
        std::vector<yt::Cue> cues = yt::Captions(t, tlang, error);
        tasks::Post([weak, cues, error, load] {
            auto self = weak.lock();
            if (!self || self->captionLoad_ != load)
                return;
            self->cues_ = cues;
            self->captionStatus_.clear();
            if (cues.empty())
            {
                self->app_->Toast(error.empty() ? "No captions" : error);
                self->captionTrack_ = -1;
            }
            self->app_->MarkDirty();
        });
    });
}

std::string PlayerScreen::ActiveCaption() const
{
    if (captionTrack_ < 0)
        return "";
    if (!captionStatus_.empty())
        return captionStatus_;
    // cues are sorted by start; collect the ones showing now (auto captions overlap a little)
    auto it = std::upper_bound(cues_.begin(), cues_.end(), positionMs_, [](int64_t pos, const yt::Cue& c) { return pos < c.startMs; });
    std::string text;
    int shown = 0;
    while (it != cues_.begin() && shown < 3)
    {
        --it;
        if (it->endMs > positionMs_)
        {
            text = text.empty() ? it->text : it->text + "\n" + text;
            shown++;
        }
        if (positionMs_ - it->startMs > 15000)
            break;
    }
    return text;
}

void PlayerScreen::ShowCaptionsMenu()
{
    if (captionTracks_.empty())
    {
        app_->Toast("This video has no captions");
        return;
    }
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::vector<MenuItem> items;
    int focus = 0;
    items.push_back({"Off", [weak] {
                         if (auto self = weak.lock())
                         {
                             self->LoadCaptions(-1, "");
                             library::GetSettings().captions = false;
                             library::SaveSettings();
                         }
                     }});
    for (size_t i = 0; i < captionTracks_.size(); i++)
    {
        std::string label = captionTracks_[i].name;
        if ((int)i == captionTrack_)
        {
            label += translateTo_.empty() ? "  \xE2\x9C\x93" : "  (translated)";
            focus = (int)items.size();
        }
        int index = (int)i;
        items.push_back({label, [weak, index] {
                             if (auto self = weak.lock())
                             {
                                 self->LoadCaptions(index, "");
                                 library::Settings& s = library::GetSettings();
                                 s.captions = true;
                                 s.captionLanguage = self->captionTracks_[index].languageCode;
                                 s.translateTo.clear();
                                 library::SaveSettings();
                             }
                         }});
    }
    if (!translations_.empty())
    {
        std::string label = "Translate to\xE2\x80\xA6";
        if (!translateTo_.empty())
            label = "Translated to " + LanguageName(translations_, translateTo_) + " \xE2\x80\x94 change";
        items.push_back({label, [weak] {
                             if (auto self = weak.lock())
                                 self->ShowTranslateMenu();
                         }});
    }
    app_->ShowMenu("Captions", items, focus);
}

void PlayerScreen::ShowTranslateMenu()
{
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::vector<MenuItem> items;
    int focus = 0;
    for (const auto& l : translations_)
    {
        std::string code = l.first;
        if (code == translateTo_)
            focus = (int)items.size();
        items.push_back({l.second + (code == translateTo_ ? "  \xE2\x9C\x93" : ""), [weak, code] {
                             auto self = weak.lock();
                             if (!self)
                                 return;
                             // translate from the track showing, else from one written by people
                             int track = self->captionTrack_;
                             if (track < 0)
                             {
                                 track = 0;
                                 for (size_t i = 0; i < self->captionTracks_.size(); i++)
                                     if (!self->captionTracks_[i].autoGenerated)
                                     {
                                         track = (int)i;
                                         break;
                                     }
                             }
                             self->LoadCaptions(track, code);
                             library::Settings& s = library::GetSettings();
                             s.captions = true;
                             s.captionLanguage = code;
                             s.translateTo = code;
                             library::SaveSettings();
                             self->app_->Toast("Captions translated by YouTube");
                         }});
    }
    app_->ShowMenu("Translate captions to", items, focus);
}

void PlayerScreen::DrawCaptions(Canvas& c, bool raised)
{
    std::string text = ActiveCaption();
    if (text.empty())
        return;
    static const int sizes[] = {30, 38, 48};
    int size = sizes[std::min(2, std::max(0, library::GetSettings().captionSize))];
    Font& font = app_->font();
    // beside the side panel when it's open
    int area = panelOpen_ ? c.width() - 860 : c.width();
    int maxW = area * 3 / 4;
    std::vector<std::string> lines = font.Wrap(text, size, maxW, 4);
    int lineH = size + size / 3;
    int bottom = raised ? c.height() - 430 : c.height() - 90;
    int y = bottom - (int)lines.size() * lineH;
    for (const auto& line : lines)
    {
        int w = font.Measure(line, size);
        int x = (area - w) / 2;
        c.FillRect(x - 16, y, w + 32, lineH, 0xC0000000);
        font.Draw(c, line, x, y + size, size, theme::Text);
        y += lineH;
    }
}

// ---- speed ----

void PlayerScreen::SetSpeed(int percent)
{
    if (!player_)
        return;
    if (player_->SetSpeed(percent))
    {
        speed_ = percent;
        app_->Toast(percent == 100 ? "Normal speed" : "Speed " + SpeedText(percent));
    }
    else
    {
        speed_ = 100;
        app_->Toast("This console's video player wouldn't change speed");
    }
    ShowHud();
}

void PlayerScreen::ShowSpeedMenu()
{
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::vector<MenuItem> items;
    int focus = 2;
    for (int i = 0; i < 7; i++)
    {
        int s = kSpeeds[i];
        if (s == speed_)
            focus = i;
        items.push_back({SpeedText(s) + (s == 100 ? " (normal)" : "") + (s == speed_ ? "  \xE2\x9C\x93" : ""), [weak, s] {
                             if (auto self = weak.lock())
                                 self->SetSpeed(s);
                         }});
    }
    app_->ShowMenu("Playback speed", items, focus);
}

// ---- account ----

void PlayerScreen::Rate(int rating)
{
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::string id = video_.id;
    int before = account_.rating;
    account_.rating = rating;
    tasks::Run([weak, id, rating, before] {
        std::string error = yt::Rate(id, rating);
        tasks::Post([weak, error, rating, before] {
            auto self = weak.lock();
            if (!self)
                return;
            if (!error.empty())
            {
                self->account_.rating = before;
                self->app_->Toast(error);
                return;
            }
            self->app_->Toast(rating > 0 ? "Liked" : rating < 0 ? "Disliked (only you and YouTube see this)" : "Rating removed");
        });
    });
}

void PlayerScreen::Subscribe(bool on)
{
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::string channel = video_.channelId, name = video_.author;
    tasks::Run([weak, channel, name, on] {
        std::string error = yt::SetSubscribed(channel, on);
        tasks::Post([weak, error, name, on] {
            auto self = weak.lock();
            if (!self)
                return;
            if (error.empty())
                self->account_.subscribed = on;
            self->app_->Toast(!error.empty() ? error : on ? "Subscribed to " + name : "Unsubscribed from " + name);
        });
    });
}

// ---- menus ----

void PlayerScreen::ShowChaptersMenu()
{
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::vector<MenuItem> items;
    int current = CurrentChapter();
    for (size_t i = 0; i < watch_.chapters.size(); i++)
    {
        const yt::Chapter& ch = watch_.chapters[i];
        int64_t at = ch.startMs;
        std::string title = ch.title;
        items.push_back({util::FormatTime(at / 1000) + "   " + title, [weak, at, title] {
                             if (auto self = weak.lock())
                                 self->SeekTo(at, title);
                         }});
    }
    app_->ShowMenu("Chapters", items, std::max(0, current));
}

void PlayerScreen::ShowMoreMenu()
{
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    auto with = [weak](std::function<void(PlayerScreen&)> fn) {
        return [weak, fn] {
            if (auto self = weak.lock())
                fn(*self);
        };
    };
    std::vector<MenuItem> items;
    items.push_back({"Description and comments", with([](PlayerScreen& s) { s.OpenPanel(); })});
    if (!watch_.chapters.empty())
        items.push_back({"Chapters (" + std::to_string(watch_.chapters.size()) + ")", with([](PlayerScreen& s) { s.ShowChaptersMenu(); })});
    if (watch_.bestMs >= 5000)
        items.push_back({"Jump to the most replayed part (" + util::FormatTime(watch_.bestMs / 1000) + ")", with([](PlayerScreen& s) {
                             s.bestOffered_ = true;
                             s.SeekTo(s.watch_.bestMs, "Jumped to the most replayed part");
                         })});
    std::string captions = "Off";
    if (captionTrack_ >= 0 && captionTrack_ < (int)captionTracks_.size())
        captions = translateTo_.empty() ? captionTracks_[captionTrack_].name : LanguageName(translations_, translateTo_) + " (translated)";
    else if (captionTracks_.empty())
        captions = "none for this video";
    items.push_back({"Captions: " + captions, with([](PlayerScreen& s) { s.ShowCaptionsMenu(); })});
    items.push_back({"Speed: " + SpeedText(speed_), with([](PlayerScreen& s) { s.ShowSpeedMenu(); })});
    if (auth::SignedIn())
    {
        int rating = account_.rating;
        items.push_back({rating > 0 ? "Liked \xE2\x9C\x93 \xE2\x80\x94 remove like" : "Like", with([rating](PlayerScreen& s) { s.Rate(rating > 0 ? 0 : 1); })});
        items.push_back({rating < 0 ? "Disliked \xE2\x9C\x93 \xE2\x80\x94 remove dislike" : "Dislike", with([rating](PlayerScreen& s) { s.Rate(rating < 0 ? 0 : -1); })});
        if (!video_.channelId.empty())
        {
            bool subscribed = account_.subscribed;
            items.push_back({(subscribed ? "Unsubscribe from " : "Subscribe to ") + video_.author, with([subscribed](PlayerScreen& s) { s.Subscribe(!subscribed); })});
        }
        std::string id = video_.id;
        App* app = app_;
        items.push_back({"Save to Watch later", [app, id] {
                             tasks::Run([app, id] {
                                 std::string error = yt::SetInWatchLater(id, true);
                                 tasks::Post([app, error] { app->Toast(error.empty() ? "Saved to Watch later" : error); });
                             });
                         }});
    }
    items.push_back({"Play from the start", with([](PlayerScreen& s) { s.SeekTo(0); })});
    yt::Video v = video_;
    App* app = app_;
    if (!v.channelId.empty())
        items.push_back({"Go to channel: " + v.author, [app, v] { app->OpenChannel(v.channelId, v.author); }});
    items.push_back({"Up next" + (app_->queue().empty() ? std::string() : " (" + std::to_string(app_->queue().size()) + " queued)"), with([](PlayerScreen& s) { s.upNextOpen_ = true; })});
    app_->ShowMenu(video_.title, items);
}

// ---- most replayed ----

void PlayerScreen::DrawHeatmap(Canvas& c, int bx, int by, int bw)
{
    const std::vector<float>& heat = watch_.heat;
    if (heat.size() < 10 || lengthMs_ <= 0)
        return;
    const int graphH = 56;
    int n = (int)heat.size();
    for (int i = 0; i < n; i++)
    {
        int x0 = bx + bw * i / n, x1 = bx + bw * (i + 1) / n;
        float v = std::max(0.0f, std::min(1.0f, heat[i]));
        int hh = std::max(2, (int)(v * graphH));
        c.FillRect(x0, by - 6 - hh, std::max(1, x1 - x0), hh, 0x55FFFFFF);
    }
    if (watch_.bestMs >= 0)
    {
        int x = bx + (int)(bw * std::min(1.0, (double)watch_.bestMs / lengthMs_));
        c.FillTriangle(x - 9, by - 6 - graphH - 16, x + 9, by - 6 - graphH - 16, x, by - 6 - graphH - 2, theme::Accent);
    }
}

// ---- description and comments ----

void PlayerScreen::OpenPanel()
{
    panelOpen_ = true;
    panelScroll_ = 0;
    if (comments_.empty() && commentsNext_.empty() && commentsError_.empty())
        commentsNext_ = watch_.commentsToken;
    if (comments_.empty())
        LoadComments();
}

void PlayerScreen::LoadComments()
{
    if (commentsLoading_ || commentsNext_.empty())
        return;
    commentsLoading_ = true;
    std::weak_ptr<PlayerScreen> weak = shared_from_this();
    std::string token = commentsNext_;
    tasks::Run([weak, token] {
        yt::CommentPage page = yt::Comments(token);
        tasks::Post([weak, page] {
            auto self = weak.lock();
            if (!self)
                return;
            self->commentsLoading_ = false;
            if (!page.count.empty())
                self->commentsCount_ = page.count;
            if (!page.error.empty() && page.comments.empty())
                self->commentsError_ = page.error;
            for (const auto& c : page.comments)
                self->comments_.push_back(c);
            self->commentsNext_ = page.continuation;
            self->app_->MarkDirty();
        });
    });
}

void PlayerScreen::DrawPanel(Canvas& c)
{
    Font& font = app_->font();
    Font& bold = app_->bold();
    const int pw = 860, px = c.width() - pw, pad = 48, textW = pw - pad * 2;
    c.FillRect(px, 0, pw, c.height(), 0xF214141A);
    int top = 40;
    c.SetClip({px, top, pw, c.height() - top - 90});
    int y = top + 50 - (int)panelScroll_;
    auto line = [&](Font& f, const std::string& text, int size, uint32_t color, int gap, int maxLines) {
        for (const auto& l : f.Wrap(text, size, textW, maxLines))
        {
            if (y > -100 && y < c.height() + 100)
                f.Draw(c, l, px + pad, y, size, color);
            y += size + gap;
        }
    };
    if (!watchLoaded_)
        line(font, "Loading\xE2\x80\xA6", 28, theme::SubText, 12, 1);
    line(bold, watch_.title.empty() ? video_.title : watch_.title, 34, theme::Text, 12, 4);
    std::string meta;
    for (const std::string& part : {watch_.views, watch_.date, watch_.likes.empty() ? std::string() : watch_.likes + " likes"})
        if (!part.empty())
            meta += (meta.empty() ? "" : "  \xE2\x80\xA2  ") + part;
    if (!meta.empty())
        line(font, meta, 24, theme::SubText, 10, 2);
    y += 14;
    std::string author = watch_.author.empty() ? video_.author : watch_.author;
    if (!author.empty())
        line(bold, author + (watch_.subscribers.empty() ? "" : "   " + watch_.subscribers), 26, theme::Text, 10, 1);
    y += 10;
    if (!watch_.chapters.empty())
    {
        line(bold, "Chapters", 26, theme::Accent, 12, 1);
        for (const auto& ch : watch_.chapters)
            line(font, util::FormatTime(ch.startMs / 1000) + "   " + ch.title, 24, theme::Text, 10, 1);
        y += 14;
    }
    if (!watch_.description.empty())
    {
        line(bold, "Description", 26, theme::Accent, 12, 1);
        line(font, watch_.description, 24, theme::Text, 10, 400);
        y += 14;
    }
    line(bold, commentsCount_.empty() ? "Comments" : commentsCount_, 26, theme::Accent, 14, 1);
    for (const auto& cm : comments_)
    {
        std::string head = cm.author + "  \xC2\xB7  " + cm.published;
        line(bold, head, 22, cm.creator ? theme::Accent : theme::SubText, 8, 1);
        line(font, cm.text, 24, theme::Text, 8, 12);
        std::string foot;
        if (!cm.likes.empty() && cm.likes != "0")
            foot += "\xE2\x99\xA5 " + cm.likes;
        if (!cm.replies.empty() && cm.replies != "0")
            foot += (foot.empty() ? "" : "    ") + cm.replies + (cm.replies == "1" ? " reply" : " replies");
        if (!foot.empty())
            line(font, foot, 20, theme::SubText, 8, 1);
        y += 18;
    }
    if (commentsLoading_)
        line(font, "Loading comments\xE2\x80\xA6", 24, theme::SubText, 10, 1);
    else if (!commentsError_.empty() && comments_.empty())
        line(font, commentsError_, 24, theme::SubText, 10, 2);
    else if (watchLoaded_ && watch_.commentsToken.empty() && comments_.empty())
        line(font, "Comments are off for this video.", 24, theme::SubText, 10, 1);
    c.ResetClip();

    // the whole panel's height, to stop scrolling at the end and load more comments near it
    panelHeight_ = y + (int)panelScroll_ - top;
    int visible = c.height() - top - 90;
    float maxScroll = (float)std::max(0, panelHeight_ - visible + 40);
    if (panelScroll_ > maxScroll)
        panelScroll_ = maxScroll;
    if (panelScroll_ > maxScroll - 1400)
        LoadComments();
    app_->DrawHints(c, c.width() - pad, c.height() - 36, {{"\xE2\x96\xB2\xE2\x96\xBC", "Scroll"}, {"L1 R1", "Page"}, {App::kCross, "Pause"}, {App::kCircle, "Close"}});
}
