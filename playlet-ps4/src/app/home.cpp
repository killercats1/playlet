#include <algorithm>

#include "../core/auth.h"
#include "../core/library.h"
#include "../core/log.h"
#include "screens.h"
#include "tasks.h"

namespace
{
const int kHeader = 140;
const int kRowH = 470;
const int kLeft = 96;
const int kTileW = 384;
const int kTileH = 216;
const int kGap = 40;

float Approach(float current, float target)
{
    float d = target - current;
    if (d > -1 && d < 1)
        return target;
    return current + d * 0.3f;
}
} // namespace

HomeScreen::HomeScreen(App* app) : Screen(app)
{
    BuildRows();
}

void HomeScreen::BuildRows()
{
    generation_++;
    rows_.clear();
    focusRow_ = 0;
    scrollY_ = 0;
    signedIn_ = auth::SignedIn();
    if (signedIn_)
    {
        Row subs;
        subs.title = "Subscriptions";
        subs.kind = Kind::Subscriptions;
        rows_.push_back(subs);
        Row rec;
        rec.title = "Recommended for you";
        rec.kind = Kind::Recommended;
        rows_.push_back(rec);
        Row later;
        later.title = "Watch later";
        later.kind = Kind::Playlist;
        later.query = "WL";
        rows_.push_back(later);
        Row liked;
        liked.title = "Liked videos";
        liked.kind = Kind::Playlist;
        liked.query = "LL";
        rows_.push_back(liked);
        Row lists;
        lists.title = "Your playlists";
        lists.kind = Kind::Playlists;
        rows_.push_back(lists);
    }
    Row history;
    history.title = "Continue watching";
    history.history = true;
    history.kind = Kind::History;
    rows_.push_back(history);
    struct Category
    {
        const char* title;
        const char* query;
        const char* filter;
    };
    const Category categories[] = {
        {"Popular music this week", "music", yt::kFilterPopularThisWeek},
        {"Gaming", "gaming", yt::kFilterPopularThisWeek},
        {"Live now", "live", yt::kFilterLive},
        {"News", "news", yt::kFilterPopularThisWeek},
        {"Sports", "sports highlights", yt::kFilterPopularThisWeek},
        {"Science & tech", "technology", yt::kFilterPopularThisWeek},
        {"Podcasts", "podcast", yt::kFilterPopularThisWeek},
        {"Comedy", "comedy", yt::kFilterPopularThisWeek},
    };
    for (const auto& cat : categories)
    {
        Row row;
        row.title = cat.title;
        row.query = cat.query;
        row.filter = cat.filter;
        rows_.push_back(row);
    }
    RefreshHistoryRow();
}

void HomeScreen::RefreshHistoryRow()
{
    for (auto& row : rows_)
    {
        if (!row.history)
            continue;
        row.videos = library::History();
        if (row.videos.size() > 30)
            row.videos.resize(30);
        row.loaded = true;
        row.focus = std::min(row.focus, std::max(0, (int)row.videos.size() - 1));
    }
}

void HomeScreen::OnShow()
{
    if (auth::SignedIn() != signedIn_)
        BuildRows(); // signed in or out in Settings
    RefreshHistoryRow();
    // the history row disappears when empty; keep focus on a real row
    auto visible = VisibleRows();
    if (std::find(visible.begin(), visible.end(), (size_t)focusRow_) == visible.end() && !visible.empty())
        focusRow_ = (int)visible[0];
}

std::vector<size_t> HomeScreen::VisibleRows() const
{
    std::vector<size_t> out;
    for (size_t i = 0; i < rows_.size(); i++)
    {
        if (rows_[i].history && rows_[i].videos.empty())
            continue;
        out.push_back(i);
    }
    return out;
}

void HomeScreen::LoadRow(size_t index)
{
    Row& row = rows_[index];
    if (row.history || row.loading || row.loaded)
        return;
    row.loading = true;
    row.error.clear();
    std::weak_ptr<HomeScreen> weak = shared_from_this();
    std::string query = row.query, filter = row.filter;
    Kind kind = row.kind;
    uint64_t generation = generation_;
    tasks::Run([weak, index, query, filter, kind, generation] {
        yt::Page page;
        std::vector<yt::Playlist> playlists;
        if (kind == Kind::Playlists)
        {
            playlists = yt::MyPlaylists(page.error);
            for (const auto& p : playlists)
            {
                // drawn as a tile: the first video's thumbnail, the name, the count
                yt::Video tile;
                tile.id = p.thumbVideo;
                tile.title = p.title;
                tile.author = "Playlist";
                tile.meta = p.meta;
                page.videos.push_back(tile);
            }
            if (page.error.empty() && playlists.empty())
                page.error = "You have no playlists yet.";
        }
        else if (kind == Kind::Playlist)
            page = yt::PlaylistVideos(query);
        else if (kind == Kind::Subscriptions)
            page = yt::Subscriptions();
        else if (kind == Kind::Recommended)
        {
            // the TV home page comes as several shelves; show them as one row
            std::vector<yt::Shelf> shelves = yt::Recommended(page.error);
            for (const auto& shelf : shelves)
                for (const auto& v : shelf.videos)
                    page.videos.push_back(v);
            if (!page.videos.empty())
                page.error.clear();
        }
        else
            page = yt::Search(query, filter);
        if (kind != Kind::Playlists)
            ApplyDeArrow(page.videos);
        tasks::Post([weak, index, page, playlists, generation] {
            auto self = weak.lock();
            if (!self || self->generation_ != generation || index >= self->rows_.size())
                return;
            Row& r = self->rows_[index];
            r.loading = false;
            r.loaded = page.error.empty();
            r.error = page.error;
            r.videos = page.videos;
            r.playlists = playlists;
            if (r.videos.size() > 60)
                r.videos.resize(60);
        });
    });
}

bool HomeScreen::Update(int64_t nowMs)
{
    bool redraw = false;
    // load the focused row and the ones around it
    auto visible = VisibleRows();
    for (size_t k = 0; k < visible.size(); k++)
    {
        if (std::abs((int)visible[k] - focusRow_) <= 2)
            LoadRow(visible[k]);
    }
    // scroll animation
    int pos = 0;
    for (size_t k = 0; k < visible.size(); k++)
        if ((int)visible[k] == focusRow_)
            pos = (int)k;
    float targetY = (float)pos * kRowH;
    float newY = Approach(scrollY_, targetY);
    if (newY != scrollY_)
    {
        scrollY_ = newY;
        redraw = true;
    }
    for (auto& row : rows_)
    {
        float target = (float)std::max(0, row.focus - 1) * (kTileW + kGap);
        float nx = Approach(row.scrollX, target);
        if (nx != row.scrollX)
        {
            row.scrollX = nx;
            redraw = true;
        }
    }
    return redraw;
}

void HomeScreen::OnButton(Button b)
{
    auto visible = VisibleRows();
    if (visible.empty())
        return;
    size_t pos = 0;
    for (size_t k = 0; k < visible.size(); k++)
        if ((int)visible[k] == focusRow_)
            pos = k;
    Row& row = rows_[visible[pos]];
    switch (b)
    {
    case Button::Up:
        if (pos > 0)
            focusRow_ = (int)visible[pos - 1];
        break;
    case Button::Down:
        if (pos + 1 < visible.size())
            focusRow_ = (int)visible[pos + 1];
        break;
    case Button::Left:
        if (row.focus > 0)
            row.focus--;
        break;
    case Button::Right:
        if (row.focus + 1 < (int)row.videos.size())
            row.focus++;
        break;
    case Button::Cross:
        if (row.kind == Kind::Playlists && row.focus < (int)row.playlists.size())
            app_->OpenPlaylist(row.playlists[row.focus].id, row.playlists[row.focus].title);
        else if (!row.videos.empty())
            app_->PlayVideo(row.videos[row.focus]);
        else if (!row.error.empty())
        {
            row.loaded = false;
            LoadRow(visible[pos]);
        }
        break;
    case Button::Square:
        if (row.kind == Kind::Playlists)
        {
            if (row.focus < (int)row.playlists.size())
                app_->OpenPlaylist(row.playlists[row.focus].id, row.playlists[row.focus].title);
        }
        else if (row.kind == Kind::Playlist && !row.videos.empty())
        {
            std::string id = row.query, title = row.title;
            yt::Video v = row.videos[row.focus];
            app_->ShowMenu(v.title, {{"Play", [this, v] { app_->PlayVideo(v); }},
                                     {"Add to the queue", [this, v] { app_->AddToQueue(v); }},
                                     {"Open all of " + title, [this, id, title] { app_->OpenPlaylist(id, title); }},
                                     {"Go to channel: " + v.author, [this, v] { app_->OpenChannel(v.channelId, v.author); }}});
        }
        else if (!row.videos.empty())
            app_->ShowVideoMenu(row.videos[row.focus], row.history);
        break;
    case Button::TouchPad:
        app_->OpenPhoneRemote();
        break;
    case Button::Triangle:
        app_->OpenSearch();
        break;
    case Button::Options:
        app_->OpenSettings();
        break;
    default:
        break;
    }
}

void HomeScreen::Draw(Canvas& c)
{
    c.Clear(theme::Background);
    auto visible = VisibleRows();
    Font& font = app_->font();
    Font& bold = app_->bold();
    for (size_t k = 0; k < visible.size(); k++)
    {
        const Row& row = rows_[visible[k]];
        int rowY = kHeader + (int)k * kRowH - (int)scrollY_;
        if (rowY + kRowH < kHeader - 40 || rowY > c.height())
            continue;
        bool rowFocused = (int)visible[k] == focusRow_;
        c.SetClip({0, kHeader - 30, c.width(), c.height() - kHeader + 30});
        bold.Draw(c, row.title, kLeft, rowY + 30, 32, rowFocused ? theme::Text : theme::SubText);
        int tileY = rowY + 66;
        if (row.videos.empty())
        {
            std::string msg = row.loading || !row.loaded ? "Loading\xE2\x80\xA6" : "Nothing here right now";
            if (!row.error.empty())
                msg = row.error + (rowFocused ? "  \xE2\x80\x94  press \xC3\x97 to try again" : "");
            for (int i = 0; i < 4; i++)
                c.FillRoundRect(kLeft + i * (kTileW + kGap), tileY, kTileW, kTileH, 14, theme::Placeholder);
            font.Draw(c, msg, kLeft + 30, tileY + kTileH / 2 + 10, 26, theme::SubText, c.width() - kLeft * 2);
            continue;
        }
        for (size_t i = 0; i < row.videos.size(); i++)
        {
            int x = kLeft + (int)i * (kTileW + kGap) - (int)row.scrollX;
            if (x + kTileW < 0 || x > c.width())
                continue;
            app_->DrawTile(c, row.videos[i], x, tileY, kTileW, kTileH, rowFocused && (int)i == row.focus);
        }
    }
    c.ResetClip();
    // header on top
    c.FillRect(0, 0, c.width(), kHeader - 30, theme::Background);
    // Playlet mark: a blue disc with a play arrow (deliberately not YouTube's red logo)
    c.FillCircle(kLeft + 26, 60, 26, theme::Accent);
    c.FillTriangle(kLeft + 18, 47, kLeft + 18, 73, kLeft + 40, 60, theme::Text);
    bold.Draw(c, "Playlet", kLeft + 70, 74, 40, theme::Text);
    app_->DrawHints(c, c.width() - kLeft, 72, {{App::kTriangle, "Search"}, {App::kSquare, "More"}, {"TOUCH PAD", "Phone remote"}, {"OPTIONS", "Settings"}});
}
