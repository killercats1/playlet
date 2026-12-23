#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../core/youtube.h"
#include "../ui/canvas.h"
#include "platform.h"

#ifndef PLAYLET_PS4_VERSION // overridable to test the update notice
#define PLAYLET_PS4_VERSION "0.3.1"
#endif

namespace theme
{
const uint32_t Background = 0xFF0F0F13;
const uint32_t Panel = 0xFF1D1D24;
const uint32_t PanelLight = 0xFF2A2A33;
const uint32_t Placeholder = 0xFF26262E;
const uint32_t Text = 0xFFFFFFFF;
const uint32_t SubText = 0xFFA8A8B3;
const uint32_t Accent = 0xFF3EA6FF;
const uint32_t Live = 0xFFE5322D;
const uint32_t Progress = 0xFFE5322D;
} // namespace theme

class App;

class Screen
{
public:
    explicit Screen(App* app) : app_(app) {}
    virtual ~Screen() = default;
    virtual void OnButton(Button b) = 0;
    virtual void Draw(Canvas& c) = 0;
    virtual bool Update(int64_t nowMs) { return false; } // true = needs redraw
    virtual void OnShow() {}                             // back on top of the stack
    virtual void OnHide() {}

protected:
    App* app_;
};

struct MenuItem
{
    std::string label;
    std::function<void()> action;
};

class App
{
public:
    App(Platform* platform, int width, int height);
    bool Init(); // fonts, data, threads
    void OnButton(Button b);
    bool Update(int64_t nowMs);
    void Draw(Canvas& c);

    // navigation
    void Push(std::shared_ptr<Screen> s);
    void Pop();
    void Replace(std::shared_ptr<Screen> s);
    std::shared_ptr<Screen> Top() const { return stack_.empty() ? nullptr : stack_.back(); }

    // overlays
    void ShowMessage(const std::string& title, const std::string& text);
    void ShowMenu(const std::string& title, std::vector<MenuItem> items, int focus = 0);
    void Toast(const std::string& text);

    // flows
    void OpenSearch();
    void PlayVideo(const yt::Video& video);
    void OpenChannel(const std::string& channelId, const std::string& name);
    void OpenSettings();
    void ShowVideoMenu(const yt::Video& video, bool inHistory);
    void OpenPlaylist(const std::string& playlistId, const std::string& title);
    void OpenPhoneRemote();

    // play queue (from the video menu or the phone remote); played before "Up next"
    void AddToQueue(const yt::Video& video);
    bool PlayNextInQueue(); // false if the queue is empty
    void RemoveFromQueue(size_t index);
    const std::deque<yt::Video>& queue() const { return queue_; }
    void PublishQueue();

    void MarkDirty() { dirty_ = true; }
    Platform* platform() { return platform_; }
    Font& font() { return regular_; }
    Font& bold() { return bold_; }
    int width() const { return width_; }
    int height() const { return height_; }
    int64_t now() const { return now_; }
    const std::string& lastQuery() const { return lastQuery_; }

    // shared drawing
    void DrawTile(Canvas& c, const yt::Video& v, int x, int y, int w, int h, bool focused);
    void DrawHint(Canvas& c, int x, int baseline, const std::string& glyph, const std::string& label, int* outWidth = nullptr);
    int DrawHints(Canvas& c, int rightX, int baseline, const std::vector<std::pair<std::string, std::string>>& hints);

    // button glyphs
    static const char* kCross;
    static const char* kCircle;
    static const char* kSquare;
    static const char* kTriangle;

private:
    Platform* platform_;
    int width_, height_;
    Font regular_, bold_;
    std::vector<std::shared_ptr<Screen>> stack_;
    // screens popped this frame: kept alive until the next Update, since a screen
    // often pops itself from inside its own OnButton/Update
    std::vector<std::shared_ptr<Screen>> graveyard_;
    bool dirty_ = true;
    int64_t now_ = 0;

    // message dialog
    bool messageOpen_ = false;
    std::string messageTitle_, messageText_;
    // menu
    bool menuOpen_ = false;
    std::string menuTitle_;
    std::vector<MenuItem> menuItems_;
    int menuFocus_ = 0;
    int menuScroll_ = 0;
    // play queue
    std::deque<yt::Video> queue_;
    // toast
    std::string toast_;
    int64_t toastUntil_ = 0;
    // keyboard
    bool keyboardOpen_ = false;
    std::string lastQuery_;

    void DrawOverlays(Canvas& c);
};
