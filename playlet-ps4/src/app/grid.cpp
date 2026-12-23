#include <algorithm>
#include <set>

#include "../core/dearrow.h"
#include "../core/library.h"
#include "screens.h"
#include "tasks.h"

namespace
{
const int kHeader = 150;
const int kCols = 4;
const int kTileW = 400;
const int kTileH = 225;
const int kGapX = 40;
const int kRowH = 410;
} // namespace

GridScreen::GridScreen(App* app, const std::string& title, const std::string& query, const std::string& channelId, const std::string& playlistId)
    : Screen(app), title_(title), query_(query), channelId_(channelId), playlistId_(playlistId)
{
}

void ApplyDeArrow(std::vector<yt::Video>& videos)
{
    if (library::GetSettings().dearrow)
        dearrow::Apply(videos);
}

void GridScreen::Start()
{
    LoadMore();
}

void GridScreen::LoadMore()
{
    if (loading_)
        return;
    bool first = videos_.empty();
    if (!first && continuation_.empty())
        return;
    loading_ = true;
    error_.clear();
    std::weak_ptr<GridScreen> weak = shared_from_this();
    std::string query = query_, channelId = channelId_, playlistId = playlistId_, continuation = continuation_;
    tasks::Run([weak, first, query, channelId, playlistId, continuation] {
        yt::Page page;
        if (!playlistId.empty())
            page = first ? yt::PlaylistVideos(playlistId) : yt::PlaylistMore(continuation);
        else if (!first)
            page = yt::SearchMore(continuation);
        else if (!channelId.empty())
            page = yt::ChannelVideos(channelId);
        else
            page = yt::Search(query);
        ApplyDeArrow(page.videos);
        tasks::Post([weak, page, first] {
            auto self = weak.lock();
            if (!self)
                return;
            self->loading_ = false;
            self->error_ = first || page.videos.empty() ? page.error : "";
            // channel pages' continuations need a browse call; we only page search results
            self->continuation_ = self->channelId_.empty() ? page.continuation : "";
            if (self->continuation_.empty() && !first && page.videos.empty())
                self->error_.clear();
            std::set<std::string> seen;
            for (const auto& v : self->videos_)
                seen.insert(v.id);
            for (const auto& v : page.videos)
                if (seen.insert(v.id).second)
                    self->videos_.push_back(v);
            if (first && page.error.empty() && page.videos.empty())
                self->error_ = "No videos found";
        });
    });
}

bool GridScreen::Update(int64_t nowMs)
{
    int focusRow = focus_ / kCols;
    float target = (float)std::max(0, focusRow - 1) * kRowH;
    float d = target - scrollY_;
    if (d > -1 && d < 1)
    {
        if (scrollY_ != target)
        {
            scrollY_ = target;
            return true;
        }
        return false;
    }
    scrollY_ += d * 0.3f;
    return true;
}

void GridScreen::OnButton(Button b)
{
    int n = (int)videos_.size();
    switch (b)
    {
    case Button::Circle:
        app_->Pop();
        return;
    case Button::Triangle:
        app_->OpenSearch();
        return;
    case Button::Options:
        app_->OpenSettings();
        return;
    default:
        break;
    }
    if (n == 0)
    {
        if (b == Button::Cross && !error_.empty())
            LoadMore();
        return;
    }
    switch (b)
    {
    case Button::Left:
        if (focus_ % kCols > 0)
            focus_--;
        break;
    case Button::Right:
        if (focus_ % kCols < kCols - 1 && focus_ + 1 < n)
            focus_++;
        break;
    case Button::Up:
        if (focus_ >= kCols)
            focus_ -= kCols;
        break;
    case Button::Down:
        if (focus_ + kCols < n)
            focus_ += kCols;
        else if (focus_ / kCols < (n - 1) / kCols)
            focus_ = n - 1;
        break;
    case Button::Cross:
        app_->PlayVideo(videos_[focus_]);
        return;
    case Button::Square:
        app_->ShowVideoMenu(videos_[focus_], false);
        return;
    case Button::R2:
        // play this list from here: the rest go in the queue
        if (!playlistId_.empty())
        {
            for (int i = focus_ + 1; i < n && i < focus_ + 50; i++)
                app_->AddToQueue(videos_[i]);
            app_->PlayVideo(videos_[focus_]);
        }
        return;
    default:
        break;
    }
    // near the end: fetch the next page
    if (focus_ / kCols >= (n - 1) / kCols - 1)
        LoadMore();
}

void GridScreen::Draw(Canvas& c)
{
    c.Clear(theme::Background);
    int left = (c.width() - (kCols * kTileW + (kCols - 1) * kGapX)) / 2;
    c.SetClip({0, kHeader - 30, c.width(), c.height() - kHeader + 30});
    for (int i = 0; i < (int)videos_.size(); i++)
    {
        int row = i / kCols, col = i % kCols;
        int y = kHeader + row * kRowH - (int)scrollY_;
        if (y + kRowH < 0 || y > c.height())
            continue;
        app_->DrawTile(c, videos_[i], left + col * (kTileW + kGapX), y, kTileW, kTileH, i == focus_);
    }
    c.ResetClip();
    if (videos_.empty())
    {
        std::string msg = loading_ ? "Loading\xE2\x80\xA6" : error_;
        if (!loading_ && !error_.empty() && error_ != "No videos found")
            msg += "  \xE2\x80\x94  press \xC3\x97 to try again";
        app_->font().Draw(c, msg, left, kHeader + 80, 30, theme::SubText, c.width() - 2 * left);
    }
    else if (loading_)
    {
        app_->font().Draw(c, "Loading more\xE2\x80\xA6", left, c.height() - 40, 24, theme::SubText);
    }
    c.FillRect(0, 0, c.width(), kHeader - 30, theme::Background);
    app_->bold().Draw(c, title_, left, 80, 40, theme::Text, 1000);
    if (!playlistId_.empty())
        app_->DrawHints(c, c.width() - left, 78, {{"R2", "Play all from here"}, {App::kCircle, "Back"}, {App::kSquare, "More"}});
    else
        app_->DrawHints(c, c.width() - left, 78, {{App::kCircle, "Back"}, {App::kTriangle, "Search"}, {App::kSquare, "More"}});
}
