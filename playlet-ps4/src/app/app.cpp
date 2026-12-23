#include "app.h"

#include <algorithm>

#include "../core/auth.h"
#include "../core/library.h"
#include "../core/storage.h"
#include "remote.h"
#include "update.h"
#include "../core/log.h"
#include "../core/util.h"
#include "screens.h"
#include "tasks.h"
#include "thumbs.h"

const char* App::kCross = "\xC3\x97";        // ×
const char* App::kCircle = "\xE2\x97\x8B";   // ○
const char* App::kSquare = "\xE2\x96\xA1";   // □
const char* App::kTriangle = "\xE2\x96\xB3"; // △

App::App(Platform* platform, int width, int height) : platform_(platform), width_(width), height_(height) {}

bool App::Init()
{
    if (!regular_.Load(platform_->AssetPath("fonts/DejaVuSans.ttf")) || !bold_.Load(platform_->AssetPath("fonts/DejaVuSans-Bold.ttf")))
    {
        Log("couldn't load fonts from %s", platform_->AssetPath("fonts").c_str());
        return false;
    }
    library::Load();
    tasks::Init(4);
    thumbs::Init(3);
    Push(std::make_shared<HomeScreen>(this));
    if (library::GetSettings().phoneRemote)
        remote::Start(this);
    update::Check(this);
    return true;
}

void App::Push(std::shared_ptr<Screen> s)
{
    if (!stack_.empty())
        stack_.back()->OnHide();
    stack_.push_back(s);
    dirty_ = true;
}

void App::Pop()
{
    if (stack_.size() <= 1)
        return; // the home screen stays (the PS button leaves the app)
    stack_.back()->OnHide();
    graveyard_.push_back(stack_.back());
    stack_.pop_back();
    stack_.back()->OnShow();
    dirty_ = true;
}

void App::Replace(std::shared_ptr<Screen> s)
{
    if (!stack_.empty())
    {
        stack_.back()->OnHide();
        graveyard_.push_back(stack_.back());
        stack_.pop_back();
    }
    stack_.push_back(s);
    dirty_ = true;
}

void App::ShowMessage(const std::string& title, const std::string& text)
{
    messageOpen_ = true;
    messageTitle_ = title;
    messageText_ = text;
    dirty_ = true;
}

void App::ShowMenu(const std::string& title, std::vector<MenuItem> items, int focus)
{
    if (items.empty())
        return;
    menuOpen_ = true;
    menuTitle_ = title;
    menuItems_ = std::move(items);
    menuFocus_ = std::max(0, std::min(focus, (int)menuItems_.size() - 1));
    menuScroll_ = 0;
    dirty_ = true;
}

void App::AddToQueue(const yt::Video& video)
{
    for (const auto& v : queue_)
        if (v.id == video.id)
        {
            Toast("Already in the queue");
            return;
        }
    queue_.push_back(video);
    PublishQueue();
    Toast("Added to the queue (" + std::to_string(queue_.size()) + ")");
}

bool App::PlayNextInQueue()
{
    if (queue_.empty())
        return false;
    yt::Video next = queue_.front();
    queue_.pop_front();
    PublishQueue();
    PlayVideo(next);
    return true;
}

void App::RemoveFromQueue(size_t index)
{
    if (index < queue_.size())
        queue_.erase(queue_.begin() + (long)index);
    PublishQueue();
}

void App::PublishQueue()
{
    remote::SetQueue(std::vector<yt::Video>(queue_.begin(), queue_.end()));
}

void App::OpenPlaylist(const std::string& playlistId, const std::string& title)
{
    auto screen = std::make_shared<GridScreen>(this, title, "", "", playlistId);
    Push(screen);
    screen->Start();
}

void App::OpenPhoneRemote()
{
    if (!remote::Running())
        remote::Start(this);
    Push(std::make_shared<RemoteScreen>(this));
}

void App::Toast(const std::string& text)
{
    toast_ = text;
    toastUntil_ = now_ + 3000;
    dirty_ = true;
}

void App::OpenSearch()
{
    keyboardOpen_ = true;
    platform_->StartKeyboard("Search YouTube", lastQuery_);
}

void App::PlayVideo(const yt::Video& video)
{
    auto screen = std::make_shared<PlayerScreen>(this, video);
    if (std::dynamic_pointer_cast<PlayerScreen>(Top()))
        Replace(screen);
    else
        Push(screen);
    screen->Start();
}

void App::OpenChannel(const std::string& channelId, const std::string& name)
{
    if (channelId.empty())
    {
        Toast("No channel for this video");
        return;
    }
    auto screen = std::make_shared<GridScreen>(this, name.empty() ? "Channel" : name, "", channelId, "");
    Push(screen);
    screen->Start();
}

void App::OpenSettings()
{
    Push(std::make_shared<SettingsScreen>(this));
}

void App::ShowVideoMenu(const yt::Video& video, bool inHistory)
{
    std::vector<MenuItem> items;
    items.push_back({"Play", [this, video] { PlayVideo(video); }});
    if (library::ResumePoint(video.id) > 0)
    {
        items.push_back({"Play from the start", [this, video] {
                             library::SetResumePoint(video.id, 0);
                             PlayVideo(video);
                         }});
    }
    items.push_back({"Add to the queue", [this, video] { AddToQueue(video); }});
    if (auth::SignedIn())
    {
        items.push_back({"Save to Watch later", [this, video] {
                             std::string id = video.id;
                             tasks::Run([this, id] {
                                 std::string error = yt::SetInWatchLater(id, true);
                                 tasks::Post([this, error] { Toast(error.empty() ? "Saved to Watch later" : error); });
                             });
                         }});
    }
    if (!video.channelId.empty())
        items.push_back({"Go to channel: " + video.author, [this, video] { OpenChannel(video.channelId, video.author); }});
    if (inHistory)
    {
        items.push_back({"Remove from history", [this, video] {
                             library::RemoveFromHistory(video.id);
                             library::SetResumePoint(video.id, 0);
                             if (Top())
                                 Top()->OnShow();
                             Toast("Removed from history");
                         }});
    }
    ShowMenu(video.title, items);
}

void App::OnButton(Button b)
{
    dirty_ = true;
    if (keyboardOpen_)
        return;
    if (messageOpen_)
    {
        if (b == Button::Cross || b == Button::Circle)
            messageOpen_ = false;
        return;
    }
    if (menuOpen_)
    {
        if (b == Button::Up)
            menuFocus_ = (menuFocus_ + (int)menuItems_.size() - 1) % (int)menuItems_.size();
        else if (b == Button::Down)
            menuFocus_ = (menuFocus_ + 1) % (int)menuItems_.size();
        else if (b == Button::L1 || b == Button::Left)
            menuFocus_ = std::max(0, menuFocus_ - 8);
        else if (b == Button::R1 || b == Button::Right)
            menuFocus_ = std::min((int)menuItems_.size() - 1, menuFocus_ + 8);
        else if (b == Button::Circle || b == Button::Square)
            menuOpen_ = false;
        else if (b == Button::Cross)
        {
            menuOpen_ = false;
            auto action = menuItems_[menuFocus_].action;
            if (action)
                action();
        }
        return;
    }
    if (auto top = Top())
        top->OnButton(b);
}

bool App::Update(int64_t nowMs)
{
    now_ = nowMs;
    graveyard_.clear();
    bool redraw = dirty_;
    dirty_ = false;
    if (tasks::RunPosted())
        redraw = true;
    if (thumbs::Update())
        redraw = true;
    if (keyboardOpen_)
    {
        std::string text;
        int state = platform_->PollKeyboard(text);
        if (state != 0)
        {
            keyboardOpen_ = false;
            redraw = true;
            std::string query = util::Trim(text);
            if (state == 1 && !query.empty())
            {
                lastQuery_ = query;
                auto screen = std::make_shared<GridScreen>(this, "Results for \"" + query + "\"", query, "", "");
                Push(screen);
                screen->Start();
            }
        }
    }
    if (!toast_.empty() && nowMs > toastUntil_)
    {
        toast_.clear();
        redraw = true;
    }
    if (auto top = Top())
    {
        if (top->Update(nowMs))
            redraw = true;
    }
    redraw = redraw || dirty_;
    dirty_ = false;
    return redraw;
}

void App::Draw(Canvas& c)
{
    if (auto top = Top())
        top->Draw(c);
    DrawOverlays(c);
}

void App::DrawOverlays(Canvas& c)
{
    if (menuOpen_)
    {
        c.FillRect(0, 0, width_, height_, 0xB0000000);
        int w = 900, rowH = 76;
        const int kMaxRows = 10; // longer menus scroll
        int count = (int)menuItems_.size();
        int shown = std::min(count, kMaxRows);
        if (menuFocus_ < menuScroll_)
            menuScroll_ = menuFocus_;
        if (menuFocus_ >= menuScroll_ + shown)
            menuScroll_ = menuFocus_ - shown + 1;
        int h = 130 + shown * rowH;
        int x = (width_ - w) / 2, y = (height_ - h) / 2;
        c.FillRoundRect(x, y, w, h, 24, theme::Panel);
        bold_.Draw(c, menuTitle_, x + 48, y + 72, 32, theme::Text, w - 96);
        for (int k = 0; k < shown; k++)
        {
            int i = menuScroll_ + k;
            int ry = y + 110 + k * rowH;
            if (i == menuFocus_)
                c.FillRoundRect(x + 24, ry, w - 48, rowH - 8, 14, theme::Accent);
            regular_.Draw(c, menuItems_[i].label, x + 56, ry + 47, 28, i == menuFocus_ ? 0xFF0A0A0A : theme::Text, w - 112);
        }
        if (count > shown)
        {
            // scroll bar
            int trackH = shown * rowH - 8;
            int barH = std::max(40, trackH * shown / count);
            int barY = y + 110 + (trackH - barH) * menuScroll_ / std::max(1, count - shown);
            c.FillRoundRect(x + w - 18, y + 110, 6, trackH, 3, 0x40FFFFFF);
            c.FillRoundRect(x + w - 18, barY, 6, barH, 3, theme::SubText);
        }
    }
    if (messageOpen_)
    {
        c.FillRect(0, 0, width_, height_, 0xB0000000);
        int w = 1000;
        auto lines = regular_.Wrap(messageText_, 28, w - 112, 8);
        int h = 220 + (int)lines.size() * 40;
        int x = (width_ - w) / 2, y = (height_ - h) / 2;
        c.FillRoundRect(x, y, w, h, 24, theme::Panel);
        bold_.Draw(c, messageTitle_, x + 56, y + 80, 36, theme::Text, w - 112);
        for (size_t i = 0; i < lines.size(); i++)
            regular_.Draw(c, lines[i], x + 56, y + 140 + (int)i * 40, 28, theme::SubText);
        DrawHints(c, x + w - 56, y + h - 44, {{kCross, "OK"}});
    }
    if (!toast_.empty())
    {
        int tw = regular_.Measure(toast_, 28) + 80;
        int x = (width_ - tw) / 2, y = height_ - 190;
        c.FillRoundRect(x, y, tw, 70, 35, 0xE6303038);
        regular_.Draw(c, toast_, x + 40, y + 46, 28, theme::Text);
    }
}

void App::DrawHint(Canvas& c, int x, int baseline, const std::string& glyph, const std::string& label, int* outWidth)
{
    uint32_t color = theme::Text;
    if (glyph == kCross)
        color = 0xFF8AB4F8;
    else if (glyph == kCircle)
        color = 0xFFFF7B7B;
    else if (glyph == kSquare)
        color = 0xFFF29BD4;
    else if (glyph == kTriangle)
        color = 0xFF55E0B8;
    int gw = bold_.Measure(glyph, 24);
    int pill = std::max(40, gw + 20);
    c.FillRoundRect(x, baseline - 31, pill, 40, 20, 0xFF33333D);
    bold_.Draw(c, glyph, x + (pill - gw) / 2, baseline - 3, 24, color);
    int lw = regular_.Draw(c, label, x + pill + 12, baseline, 26, theme::SubText);
    if (outWidth)
        *outWidth = pill + 12 + lw;
}

int App::DrawHints(Canvas& c, int rightX, int baseline, const std::vector<std::pair<std::string, std::string>>& hints)
{
    // measure first so the row ends at rightX
    int total = 0;
    std::vector<int> widths;
    for (const auto& h : hints)
    {
        int gw = bold_.Measure(h.first, 24);
        int w = std::max(40, gw + 20) + 12 + regular_.Measure(h.second, 26);
        widths.push_back(w);
        total += w + 40;
    }
    int x = rightX - total + 40;
    int startX = x;
    for (size_t i = 0; i < hints.size(); i++)
    {
        DrawHint(c, x, baseline, hints[i].first, hints[i].second);
        x += widths[i] + 40;
    }
    return startX;
}

static int ParseDuration(const std::string& d)
{
    int total = 0, part = 0;
    bool any = false;
    for (char ch : d)
    {
        if (ch >= '0' && ch <= '9')
        {
            part = part * 10 + (ch - '0');
            any = true;
        }
        else if (ch == ':')
        {
            total = total * 60 + part;
            part = 0;
        }
        else
            return 0;
    }
    return any ? total * 60 + part : 0;
}

void App::DrawTile(Canvas& c, const yt::Video& v, int x, int y, int w, int h, bool focused)
{
    if (focused)
        c.StrokeRoundRect(x - 9, y - 9, w + 18, h + 18, 22, 6, theme::Accent);
    auto img = thumbs::Get(v.id, w, h);
    if (img)
        c.DrawImageRounded(*img, x, y, 14);
    else
        c.FillRoundRect(x, y, w, h, 14, theme::Placeholder);

    // resume progress
    int total = ParseDuration(v.duration);
    double resume = library::ResumePoint(v.id);
    if (total > 0 && resume > 0)
    {
        int pw = (int)(w * std::min(1.0, resume / total));
        c.FillRect(x, y + h - 6, w, 6, 0x80FFFFFF);
        c.FillRect(x, y + h - 6, pw, 6, theme::Progress);
    }
    // duration / LIVE badge
    std::string badge = v.live ? "LIVE" : v.duration;
    if (!badge.empty())
    {
        int bw = bold_.Measure(badge, 20) + 20;
        int bx = x + w - bw - 10, by = y + h - 44;
        c.FillRoundRect(bx, by, bw, 32, 8, v.live ? theme::Live : 0xD0000000);
        bold_.Draw(c, badge, bx + 10, by + 24, 20, theme::Text);
    }
    auto lines = (focused ? bold_ : regular_).Wrap(v.title, 24, w, 2);
    int ty = y + h + 40;
    for (const auto& line : lines)
    {
        (focused ? bold_ : regular_).Draw(c, line, x, ty, 24, theme::Text);
        ty += 32;
    }
    if (lines.size() < 2)
        ty += 32;
    regular_.Draw(c, v.author, x, ty + 4, 21, theme::SubText, w);
    if (!v.meta.empty())
        regular_.Draw(c, v.meta, x, ty + 34, 21, theme::SubText, w);
}
