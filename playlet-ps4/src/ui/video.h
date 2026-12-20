#pragma once

#include <cstdint>
#include <vector>

#include "canvas.h"

// One decoded frame in NV12 (what the PS4's hardware decoder hands back):
// a full-size Y plane followed by a half-size interleaved UV plane.
struct VideoFrame
{
    const uint8_t* y = nullptr;
    const uint8_t* uv = nullptr;
    int yPitch = 0;
    int uvPitch = 0;
    int width = 0;  // visible size, after cropping
    int height = 0;
};

// Keeps the latest frame converted and scaled to the screen, so the overlay can be
// redrawn on top without converting again.
class VideoLayer
{
public:
    void Resize(int screenW, int screenH);
    void Upload(const VideoFrame& frame);
    void Draw(Canvas& canvas) const; // copies the full layer (letterboxed, black bars)
    bool HasFrame() const { return hasFrame_; }
    void Reset() { hasFrame_ = false; }

private:
    int screenW_ = 0, screenH_ = 0;
    std::vector<uint32_t> src_;    // frame converted at its own size
    std::vector<uint32_t> screen_; // scaled to the screen
    bool hasFrame_ = false;
};

void Nv12ToArgb(const VideoFrame& f, uint32_t* dst, int dstStride, int rowBegin, int rowEnd);
