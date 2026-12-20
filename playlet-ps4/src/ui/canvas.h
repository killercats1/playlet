#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Software rendering into a 32-bit ARGB buffer (0xAARRGGBB, the PS4 video out format).

struct Image
{
    int width = 0;
    int height = 0;
    std::vector<uint32_t> pixels; // ARGB, opaque

    // Decodes JPEG/PNG and scales (cover-crop) to exactly w x h. Empty image on failure.
    static std::shared_ptr<Image> Decode(const std::string& data, int w, int h);
};

struct Rect
{
    int x, y, w, h;
};

class Canvas
{
public:
    Canvas(uint32_t* pixels, int width, int height, int stride);

    int width() const { return width_; }
    int height() const { return height_; }
    uint32_t* pixels() { return pixels_; }
    int stride() const { return stride_; }

    void SetClip(Rect r);
    void ResetClip();
    Rect clip() const { return clip_; }

    void Clear(uint32_t color);
    void FillRect(int x, int y, int w, int h, uint32_t argb);              // alpha-blended when A < 255
    void FillRoundRect(int x, int y, int w, int h, int radius, uint32_t argb);
    void StrokeRoundRect(int x, int y, int w, int h, int radius, int thickness, uint32_t argb);
    void FillCircle(int cx, int cy, int r, uint32_t argb);
    void VerticalGradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom);
    void DrawImage(const Image& img, int x, int y, uint8_t alpha = 255);
    void DrawImageRounded(const Image& img, int x, int y, int radius);
    void FillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t argb);

private:
    friend class Font;
    uint32_t* pixels_;
    int width_, height_, stride_;
    Rect clip_;
    void BlendPixel(uint32_t* p, uint32_t argb, int coverage);
};

class Font
{
public:
    bool Load(const std::string& path);
    // Draws a single line; returns the advance width. maxWidth > 0 ellipsizes.
    int Draw(Canvas& c, const std::string& text, int x, int baseline, int size, uint32_t color, int maxWidth = 0);
    int Measure(const std::string& text, int size);
    // Word-wraps into at most maxLines lines (last line ellipsized).
    std::vector<std::string> Wrap(const std::string& text, int size, int maxWidth, int maxLines);
    int Ascent(int size);

private:
    struct Glyph
    {
        int w = 0, h = 0, xoff = 0, yoff = 0;
        int advance = 0;
        std::vector<uint8_t> alpha;
    };
    const Glyph& GetGlyph(uint32_t codepoint, int size);
    int Kern(uint32_t a, uint32_t b, int size);
    std::string EllipsizeToWidth(const std::string& text, int size, int maxWidth);

    std::vector<uint8_t> data_;
    std::shared_ptr<void> info_; // stbtt_fontinfo
    std::unordered_map<uint64_t, Glyph> cache_;
};

// Bilinear scale of an ARGB buffer region (used for video and thumbnails).
void ScaleBilinear(const uint32_t* src, int sw, int sh, int sstride, uint32_t* dst, int dw, int dh, int dstride, int rowBegin, int rowEnd);
