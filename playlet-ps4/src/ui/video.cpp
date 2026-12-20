#include "video.h"

#include <algorithm>
#include <cstring>

#include "parallel.h"

static inline uint8_t Clamp(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

// BT.709, limited range (YouTube's HD and SD streams), 8.8 fixed point.
void Nv12ToArgb(const VideoFrame& f, uint32_t* dst, int dstStride, int rowBegin, int rowEnd)
{
    for (int y = rowBegin; y < rowEnd; y++)
    {
        const uint8_t* yRow = f.y + (size_t)y * f.yPitch;
        const uint8_t* uvRow = f.uv + (size_t)(y >> 1) * f.uvPitch;
        uint32_t* out = dst + (size_t)y * dstStride;
        for (int x = 0; x < f.width; x += 2)
        {
            int u = uvRow[x] - 128;
            int v = uvRow[x + 1] - 128;
            int rAdd = 459 * v + 128;
            int gAdd = -55 * u - 136 * v + 128;
            int bAdd = 541 * u + 128;
            int y0 = 298 * (yRow[x] - 16);
            out[x] = 0xFF000000u | (Clamp((y0 + rAdd) >> 8) << 16) | (Clamp((y0 + gAdd) >> 8) << 8) | Clamp((y0 + bAdd) >> 8);
            if (x + 1 < f.width)
            {
                int y1 = 298 * (yRow[x + 1] - 16);
                out[x + 1] = 0xFF000000u | (Clamp((y1 + rAdd) >> 8) << 16) | (Clamp((y1 + gAdd) >> 8) << 8) | Clamp((y1 + bAdd) >> 8);
            }
        }
    }
}

void VideoLayer::Resize(int screenW, int screenH)
{
    screenW_ = screenW;
    screenH_ = screenH;
    screen_.assign((size_t)screenW * screenH, 0xFF000000);
    hasFrame_ = false;
}

void VideoLayer::Upload(const VideoFrame& f)
{
    if (f.width <= 0 || f.height <= 0 || !f.y || !f.uv || screenW_ == 0)
        return;
    // Fit inside the screen, keeping the aspect ratio
    int dw = screenW_, dh = (int)((int64_t)screenW_ * f.height / f.width);
    if (dh > screenH_)
    {
        dh = screenH_;
        dw = (int)((int64_t)screenH_ * f.width / f.height);
    }
    int dx = (screenW_ - dw) / 2, dy = (screenH_ - dh) / 2;

    bool direct = (dw == f.width && dh == f.height);
    if (!direct)
        src_.resize((size_t)f.width * f.height);

    uint32_t* convertTarget = direct ? screen_.data() + (size_t)dy * screenW_ + dx : src_.data();
    int convertStride = direct ? screenW_ : f.width;
    parallel::For(f.height, [&](int begin, int end) { Nv12ToArgb(f, convertTarget, convertStride, begin, end); });

    if (!direct)
    {
        uint32_t* target = screen_.data() + (size_t)dy * screenW_ + dx;
        const uint32_t* src = src_.data();
        int sw = f.width, sh = f.height, stride = screenW_;
        parallel::For(dh, [&](int begin, int end) { ScaleBilinear(src, sw, sh, sw, target, dw, dh, stride, begin, end); });
    }
    if (!hasFrame_ || dx > 0 || dy > 0)
    {
        // black bars
        for (int y = 0; y < screenH_; y++)
        {
            uint32_t* row = screen_.data() + (size_t)y * screenW_;
            if (y < dy || y >= dy + dh)
            {
                std::fill(row, row + screenW_, 0xFF000000);
                continue;
            }
            std::fill(row, row + dx, 0xFF000000);
            std::fill(row + dx + dw, row + screenW_, 0xFF000000);
        }
    }
    hasFrame_ = true;
}

void VideoLayer::Draw(Canvas& canvas) const
{
    int h = std::min(screenH_, canvas.height());
    int w = std::min(screenW_, canvas.width());
    parallel::For(h, [&](int begin, int end) {
        for (int y = begin; y < end; y++)
            memcpy(canvas.pixels() + (size_t)y * canvas.stride(), screen_.data() + (size_t)y * screenW_, (size_t)w * 4);
    });
}
