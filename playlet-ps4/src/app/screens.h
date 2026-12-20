#pragma once

#include <memory>
#include <string>
#include <vector>

#include "../core/sponsorblock.h"
#include "../core/youtube.h"
#include "../ui/video.h"
#include "app.h"

// Home: rows of videos (continue watching + popular categories)
class HomeScreen : public Screen, public std::enable_shared_from_this<HomeScreen>
{
public:
    explicit HomeScreen(App* app);
    void OnButton(Button b) override;
    void Draw(Canvas& c) override;
    bool Update(int64_t nowMs) override;
    void OnShow() override;

private:
    enum class Kind
    {
        Search,
        History,
        Subscriptions,
        Recommended,
    };
    struct Row
    {
        std::string title;
        std::string query;
        std::string filter;
        Kind kind = Kind::Search;
        bool history = false;
        std::vector<yt::Video> videos;
        bool loading = false;
        bool loaded = false;
        std::string error;
        int focus = 0;
        float scrollX = 0;
    };
    std::vector<Row> rows_;
    int focusRow_ = 0;
    float scrollY_ = 0;
    bool signedIn_ = false;
    uint64_t generation_ = 0; // bumped when the rows are rebuilt; stale loads are dropped
    void BuildRows();
    void LoadRow(size_t index);
    void RefreshHistoryRow();
    std::vector<size_t> VisibleRows() const;
};

// Sign in with a code entered on a phone or computer
class SignInScreen : public Screen, public std::enable_shared_from_this<SignInScreen>
{
public:
    explicit SignInScreen(App* app);
    void OnButton(Button b) override;
    void Draw(Canvas& c) override;
    bool Update(int64_t nowMs) override;

private:
    void RequestCode();
    std::string url_, code_, deviceCode_;
    int interval_ = 5;
    int64_t expiresAt_ = 0;
    int64_t nextPoll_ = 0;
    bool busy_ = false;
    bool started_ = false;
    std::string status_;
    std::string error_;
};

// Grid of videos: search results or a channel's uploads
class GridScreen : public Screen, public std::enable_shared_from_this<GridScreen>
{
public:
    GridScreen(App* app, const std::string& title, const std::string& query, const std::string& channelId);
    void OnButton(Button b) override;
    void Draw(Canvas& c) override;
    bool Update(int64_t nowMs) override;
    void Start();

private:
    std::string title_, query_, channelId_;
    std::vector<yt::Video> videos_;
    std::string continuation_;
    bool loading_ = false;
    std::string error_;
    int focus_ = 0;
    float scrollY_ = 0;
    void LoadMore();
};

class PlayerScreen : public Screen, public std::enable_shared_from_this<PlayerScreen>
{
public:
    PlayerScreen(App* app, const yt::Video& video);
    ~PlayerScreen() override;
    void OnButton(Button b) override;
    void Draw(Canvas& c) override;
    bool Update(int64_t nowMs) override;
    void Start();

private:
    yt::Video video_;
    std::unique_ptr<Player> player_;
    VideoLayer layer_;
    std::string error_;
    std::string status_ = "Loading\xE2\x80\xA6";
    int64_t lengthMs_ = 0;
    int64_t positionMs_ = 0;
    bool started_ = false;
    bool ended_ = false;
    std::string qualityLabel_;

    // overlay
    int64_t hudUntil_ = 0;
    bool upNextOpen_ = false;
    int upNextFocus_ = 0;
    std::vector<yt::Video> related_;
    int64_t autoplayAt_ = 0; // countdown to the next video

    // SponsorBlock
    std::vector<sponsorblock::Segment> segments_;
    std::vector<std::string> handled_; // segment UUIDs already skipped / declined
    const sponsorblock::Segment* prompt_ = nullptr;
    struct LastSkip
    {
        double from = 0;
        std::string uuid;
        int64_t until = 0;
    } lastSkip_;
    bool muted_ = false;
    bool fullLabelShown_ = false;

    yt::Votes votes_;
    int64_t lastResumeSave_ = 0;
    bool lastHud_ = false;
    int64_t lastSecond_ = -1;

    void OpenStream(const yt::Stream& stream);
    void CheckSegments();
    void ShowHud(int64_t ms = 4000);
    void SaveResume();
    void PlayNext(size_t index);
    bool Handled(const std::string& uuid) const;
    void DrawHud(Canvas& c);
    void DrawUpNext(Canvas& c);
};

class SettingsScreen : public Screen
{
public:
    explicit SettingsScreen(App* app);
    void OnButton(Button b) override;
    void Draw(Canvas& c) override;

private:
    struct Item
    {
        std::string section; // non-empty = a heading row
        std::string label;
        std::function<std::string()> value;
        std::function<void(int dir)> change; // dir: -1 / +1 / 0 (press)
    };
    std::vector<Item> items_;
    int focus_ = 0;
    float scrollY_ = 0;
};
