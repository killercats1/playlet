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
        Playlist,  // query = playlist id (WL, LL, ...)
        Playlists, // the account's own playlists
    };
    struct Row
    {
        std::string title;
        std::string query;
        std::string filter;
        Kind kind = Kind::Search;
        bool history = false;
        std::vector<yt::Video> videos;
        std::vector<yt::Playlist> playlists; // Kind::Playlists: one per tile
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
    GridScreen(App* app, const std::string& title, const std::string& query, const std::string& channelId, const std::string& playlistId);
    void OnButton(Button b) override;
    void Draw(Canvas& c) override;
    bool Update(int64_t nowMs) override;
    void Start();

private:
    std::string title_, query_, channelId_, playlistId_;
    std::vector<yt::Video> videos_;
    std::string continuation_;
    bool loading_ = false;
    std::string error_;
    int focus_ = 0;
    float scrollY_ = 0;
    void LoadMore();
};

// Phone remote: QR code and address (app/remote.h)
class RemoteScreen : public Screen
{
public:
    explicit RemoteScreen(App* app);
    void OnButton(Button b) override;
    void Draw(Canvas& c) override;
    bool Update(int64_t nowMs) override;

private:
    std::string url_;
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

    // watch page: details, chapters, most replayed
    yt::WatchInfo watch_;
    bool watchLoaded_ = false;
    bool bestOffered_ = false; // "Jump to the most replayed part" prompt shown
    bool bestPrompt_ = false;
    int CurrentChapter() const;
    void SeekTo(int64_t ms, const std::string& toast = "");

    // captions
    std::vector<yt::CaptionTrack> captionTracks_;
    std::vector<std::pair<std::string, std::string>> translations_;
    std::vector<yt::Cue> cues_;
    int captionTrack_ = -1; // index in captionTracks_, -1 = off
    std::string translateTo_;
    std::string captionStatus_;
    uint64_t captionLoad_ = 0; // bumped per load; stale results are dropped
    void LoadCaptions(int track, const std::string& tlang);
    void ShowCaptionsMenu();
    void ShowTranslateMenu();
    std::string ActiveCaption() const;

    // speed
    int speed_ = 100;
    void SetSpeed(int percent);
    void ShowSpeedMenu();

    // account
    yt::AccountState account_;
    void Rate(int rating);
    void Subscribe(bool on);

    // side panel: description and comments
    bool panelOpen_ = false;
    float panelScroll_ = 0;
    std::vector<yt::Comment> comments_;
    std::string commentsCount_, commentsNext_, commentsError_;
    bool commentsLoading_ = false;
    void OpenPanel();
    void LoadComments();
    void DrawPanel(Canvas& c);
    int panelHeight_ = 0;

    void ShowMoreMenu();
    void ShowChaptersMenu();
    void DrawCaptions(Canvas& c, bool hud);
    void DrawHeatmap(Canvas& c, int bx, int by, int bw);
    int64_t lastRemotePush_ = 0;
    std::string lastCaption_;
    std::vector<yt::Video> UpNext() const; // the queue, then related videos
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

// DeArrow for a list, on a worker thread, when the setting is on
void ApplyDeArrow(std::vector<yt::Video>& videos);
