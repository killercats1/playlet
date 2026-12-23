#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "../ui/video.h"

enum class Button
{
    Up,
    Down,
    Left,
    Right,
    Cross,
    Circle,
    Square,
    Triangle,
    L1,
    R1,
    L2,
    R2,
    Options,
    TouchPad,
};

// What to play: either one file with audio and video, or separate video + audio files.
struct PlaySource
{
    std::string muxedUrl;
    int64_t muxedLength = 0;
    std::string videoUrl;
    int64_t videoLength = 0;
    std::string audioUrl;
    int64_t audioLength = 0;
    bool hls = false; // muxedUrl is an HLS playlist (live)
    int64_t startMs = 0;
    int64_t durationMs = 0;
};

class Player
{
public:
    enum class State
    {
        Loading,
        Playing,
        Paused,
        Buffering,
        Ended,
        Error,
    };

    virtual ~Player() = default;
    virtual void Open(const PlaySource& source) = 0;
    virtual void Update() = 0; // called every loop on the UI thread
    virtual State GetState() const = 0;
    virtual std::string GetError() const = 0;
    virtual int64_t PositionMs() = 0;
    virtual void Pause() = 0;
    virtual void Resume() = 0;
    virtual void Seek(int64_t ms) = 0;
    virtual void SetMuted(bool muted) = 0;
    // Playback speed in percent (100 = normal). false if this player can't.
    virtual bool SetSpeed(int percent) { return percent == 100; }
    // true when a new frame is ready; the frame stays valid until the next call
    virtual bool NextFrame(VideoFrame& out) = 0;
};

class Platform
{
public:
    virtual ~Platform() = default;
    virtual std::unique_ptr<Player> CreatePlayer() = 0;
    // On-screen keyboard (the system one on PS4).
    virtual void StartKeyboard(const std::string& title, const std::string& initialText) = 0;
    // 0 = still open, 1 = finished (text filled in), -1 = cancelled
    virtual int PollKeyboard(std::string& text) = 0;
    virtual std::string AssetPath(const std::string& name) = 0;
};
