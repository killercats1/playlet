#include "canvas.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../core/storage.h"
#include "../core/util.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "../../third_party/stb/stb_image.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "../../third_party/stb/stb_truetype.h"

static inline uint32_t Lerp(uint32_t a, uint32_t b, uint32_t f) // f: 0..256 (weight of b)
{
    uint32_t inv = 256 - f;
    uint32_t rb = (((a & 0xFF00FF) * inv + (b & 0xFF00FF) * f) >> 8) & 0xFF00FF;
    uint32_t g = (((a & 0x00FF00) * inv + (b & 0x00FF00) * f) >> 8) & 0x00FF00;
    return 0xFF000000 | rb | g;
}

// ---------------------------------------------------------------------------
// Image

void ScaleBilinear(const uint32_t* src, int sw, int sh, int sstride, uint32_t* dst, int dw, int dh, int dstride, int rowBegin, int rowEnd)
{
    if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
        return;
    std::vector<int> x0(dw), x1(dw);
    std::vector<uint32_t> fx(dw);
    for (int x = 0; x < dw; x++)
    {
        float s = (x + 0.5f) * sw / dw - 0.5f;
        if (s < 0)
            s = 0;
        int i = (int)s;
        if (i >= sw - 1)
        {
            x0[x] = x1[x] = sw - 1;
            fx[x] = 0;
        }
        else
        {
            x0[x] = i;
            x1[x] = i + 1;
            fx[x] = (uint32_t)((s - i) * 256);
        }
    }
    for (int y = rowBegin; y < rowEnd; y++)
    {
        float s = (y + 0.5f) * sh / dh - 0.5f;
        if (s < 0)
            s = 0;
        int y0 = (int)s;
        int y1 = y0 + 1;
        uint32_t fy = (uint32_t)((s - y0) * 256);
        if (y0 >= sh - 1)
        {
            y0 = y1 = sh - 1;
            fy = 0;
        }
        const uint32_t* r0 = src + (size_t)y0 * sstride;
        const uint32_t* r1 = src + (size_t)y1 * sstride;
        uint32_t* out = dst + (size_t)y * dstride;
        if (fy == 0)
        {
            for (int x = 0; x < dw; x++)
                out[x] = Lerp(r0[x0[x]], r0[x1[x]], fx[x]);
        }
        else
        {
            for (int x = 0; x < dw; x++)
            {
                uint32_t top = Lerp(r0[x0[x]], r0[x1[x]], fx[x]);
                uint32_t bottom = Lerp(r1[x0[x]], r1[x1[x]], fx[x]);
                out[x] = Lerp(top, bottom, fy);
            }
        }
    }
}

std::shared_ptr<Image> Image::Decode(const std::string& data, int w, int h)
{
    int iw = 0, ih = 0, comp = 0;
    unsigned char* rgba = stbi_load_from_memory((const unsigned char*)data.data(), (int)data.size(), &iw, &ih, &comp, 4);
    if (!rgba)
        return nullptr;
    std::vector<uint32_t> argb((size_t)iw * ih);
    for (size_t i = 0; i < argb.size(); i++)
    {
        const unsigned char* p = rgba + i * 4;
        argb[i] = 0xFF000000u | (p[0] << 16) | (p[1] << 8) | p[2];
    }
    stbi_image_free(rgba);

    // cover-crop to the target aspect ratio
    int cx = 0, cy = 0, cw = iw, ch = ih;
    if ((int64_t)iw * h > (int64_t)ih * w)
    {
        cw = (int)((int64_t)ih * w / h);
        cx = (iw - cw) / 2;
    }
    else
    {
        ch = (int)((int64_t)iw * h / w);
        cy = (ih - ch) / 2;
    }
    auto img = std::make_shared<Image>();
    img->width = w;
    img->height = h;
    img->pixels.resize((size_t)w * h);
    ScaleBilinear(argb.data() + (size_t)cy * iw + cx, cw, ch, iw, img->pixels.data(), w, h, w, 0, h);
    return img;
}

// ---------------------------------------------------------------------------
// Canvas

Canvas::Canvas(uint32_t* pixels, int width, int height, int stride)
    : pixels_(pixels), width_(width), height_(height), stride_(stride)
{
    ResetClip();
}

void Canvas::SetClip(Rect r)
{
    int x0 = std::max(0, r.x), y0 = std::max(0, r.y);
    int x1 = std::min(width_, r.x + r.w), y1 = std::min(height_, r.y + r.h);
    clip_ = {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

void Canvas::ResetClip()
{
    clip_ = {0, 0, width_, height_};
}

void Canvas::Clear(uint32_t color)
{
    for (int y = 0; y < height_; y++)
        std::fill(pixels_ + (size_t)y * stride_, pixels_ + (size_t)y * stride_ + width_, color);
}

inline void Canvas::BlendPixel(uint32_t* p, uint32_t argb, int coverage)
{
    uint32_t a = ((argb >> 24) * (uint32_t)coverage + 127) / 255;
    if (a >= 255)
    {
        *p = argb | 0xFF000000;
        return;
    }
    if (a == 0)
        return;
    *p = Lerp(*p, argb, a + (a >> 7));
}

void Canvas::FillRect(int x, int y, int w, int h, uint32_t argb)
{
    int x0 = std::max(x, clip_.x), y0 = std::max(y, clip_.y);
    int x1 = std::min(x + w, clip_.x + clip_.w), y1 = std::min(y + h, clip_.y + clip_.h);
    if (x0 >= x1 || y0 >= y1)
        return;
    uint32_t a = argb >> 24;
    if (a == 0)
        return;
    for (int yy = y0; yy < y1; yy++)
    {
        uint32_t* row = pixels_ + (size_t)yy * stride_;
        if (a == 255)
        {
            std::fill(row + x0, row + x1, argb);
        }
        else
        {
            uint32_t f = a + (a >> 7);
            for (int xx = x0; xx < x1; xx++)
                row[xx] = Lerp(row[xx], argb, f);
        }
    }
}

// Coverage (0..255) of the pixel (px, py) by a circle at (cx, cy) with radius r.
static inline int CircleCoverage(float px, float py, float cx, float cy, float r)
{
    float d = std::sqrt((px - cx) * (px - cx) + (py - cy) * (py - cy));
    float c = r - d + 0.5f;
    if (c <= 0)
        return 0;
    if (c >= 1)
        return 255;
    return (int)(c * 255);
}

void Canvas::FillRoundRect(int x, int y, int w, int h, int radius, uint32_t argb)
{
    radius = std::min(radius, std::min(w, h) / 2);
    if (radius <= 0)
    {
        FillRect(x, y, w, h, argb);
        return;
    }
    // middle band and side bands
    FillRect(x, y + radius, w, h - 2 * radius, argb);
    FillRect(x + radius, y, w - 2 * radius, radius, argb);
    FillRect(x + radius, y + h - radius, w - 2 * radius, radius, argb);
    // corners
    for (int corner = 0; corner < 4; corner++)
    {
        int bx = (corner & 1) ? x + w - radius : x;
        int by = (corner & 2) ? y + h - radius : y;
        float cx = (corner & 1) ? (float)(x + w - radius) : (float)(x + radius);
        float cy = (corner & 2) ? (float)(y + h - radius) : (float)(y + radius);
        for (int yy = by; yy < by + radius; yy++)
        {
            if (yy < clip_.y || yy >= clip_.y + clip_.h)
                continue;
            uint32_t* row = pixels_ + (size_t)yy * stride_;
            for (int xx = bx; xx < bx + radius; xx++)
            {
                if (xx < clip_.x || xx >= clip_.x + clip_.w)
                    continue;
                int cov = CircleCoverage(xx + 0.5f, yy + 0.5f, cx, cy, (float)radius);
                if (cov)
                    BlendPixel(row + xx, argb, cov);
            }
        }
    }
}

void Canvas::StrokeRoundRect(int x, int y, int w, int h, int radius, int t, uint32_t argb)
{
    radius = std::min(radius, std::min(w, h) / 2);
    FillRect(x + radius, y, w - 2 * radius, t, argb);
    FillRect(x + radius, y + h - t, w - 2 * radius, t, argb);
    FillRect(x, y + radius, t, h - 2 * radius, argb);
    FillRect(x + w - t, y + radius, t, h - 2 * radius, argb);
    for (int corner = 0; corner < 4; corner++)
    {
        int bx = (corner & 1) ? x + w - radius : x;
        int by = (corner & 2) ? y + h - radius : y;
        float cx = (corner & 1) ? (float)(x + w - radius) : (float)(x + radius);
        float cy = (corner & 2) ? (float)(y + h - radius) : (float)(y + radius);
        for (int yy = by; yy < by + radius; yy++)
        {
            if (yy < clip_.y || yy >= clip_.y + clip_.h)
                continue;
            uint32_t* row = pixels_ + (size_t)yy * stride_;
            for (int xx = bx; xx < bx + radius; xx++)
            {
                if (xx < clip_.x || xx >= clip_.x + clip_.w)
                    continue;
                int outer = CircleCoverage(xx + 0.5f, yy + 0.5f, cx, cy, (float)radius);
                int inner = CircleCoverage(xx + 0.5f, yy + 0.5f, cx, cy, (float)(radius - t));
                int cov = outer - inner;
                if (cov > 0)
                    BlendPixel(row + xx, argb, cov);
            }
        }
    }
}

void Canvas::FillCircle(int cx, int cy, int r, uint32_t argb)
{
    for (int yy = cy - r - 1; yy <= cy + r + 1; yy++)
    {
        if (yy < clip_.y || yy >= clip_.y + clip_.h)
            continue;
        uint32_t* row = pixels_ + (size_t)yy * stride_;
        for (int xx = cx - r - 1; xx <= cx + r + 1; xx++)
        {
            if (xx < clip_.x || xx >= clip_.x + clip_.w)
                continue;
            int cov = CircleCoverage(xx + 0.5f, yy + 0.5f, (float)cx, (float)cy, (float)r);
            if (cov)
                BlendPixel(row + xx, argb, cov);
        }
    }
}

void Canvas::VerticalGradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
    for (int i = 0; i < h; i++)
    {
        float t = h > 1 ? (float)i / (h - 1) : 0;
        uint32_t c = 0;
        for (int shift = 0; shift < 32; shift += 8)
        {
            int a = (top >> shift) & 0xFF, b = (bottom >> shift) & 0xFF;
            c |= (uint32_t)(a + (b - a) * t + 0.5f) << shift;
        }
        FillRect(x, y + i, w, 1, c);
    }
}

void Canvas::DrawImage(const Image& img, int x, int y, uint8_t alpha)
{
    int x0 = std::max(x, clip_.x), y0 = std::max(y, clip_.y);
    int x1 = std::min(x + img.width, clip_.x + clip_.w), y1 = std::min(y + img.height, clip_.y + clip_.h);
    if (x0 >= x1 || y0 >= y1)
        return;
    for (int yy = y0; yy < y1; yy++)
    {
        const uint32_t* src = img.pixels.data() + (size_t)(yy - y) * img.width + (x0 - x);
        uint32_t* dst = pixels_ + (size_t)yy * stride_ + x0;
        if (alpha == 255)
        {
            memcpy(dst, src, (size_t)(x1 - x0) * 4);
        }
        else
        {
            uint32_t f = alpha + (alpha >> 7);
            for (int i = 0; i < x1 - x0; i++)
                dst[i] = Lerp(dst[i], src[i], f);
        }
    }
}

void Canvas::DrawImageRounded(const Image& img, int x, int y, int radius)
{
    radius = std::min(radius, std::min(img.width, img.height) / 2);
    for (int yy = std::max(y, clip_.y); yy < std::min(y + img.height, clip_.y + clip_.h); yy++)
    {
        int ry = yy - y;
        const uint32_t* src = img.pixels.data() + (size_t)ry * img.width;
        uint32_t* dst = pixels_ + (size_t)yy * stride_;
        bool cornerRow = ry < radius || ry >= img.height - radius;
        int xBegin = std::max(x, clip_.x), xEnd = std::min(x + img.width, clip_.x + clip_.w);
        if (!cornerRow)
        {
            if (xEnd > xBegin)
                memcpy(dst + xBegin, src + (xBegin - x), (size_t)(xEnd - xBegin) * 4);
            continue;
        }
        float cy = ry < radius ? (float)radius : (float)(img.height - radius);
        for (int xx = xBegin; xx < xEnd; xx++)
        {
            int rx = xx - x;
            int cov = 255;
            if (rx < radius)
                cov = CircleCoverage(rx + 0.5f, ry + 0.5f, (float)radius, cy, (float)radius);
            else if (rx >= img.width - radius)
                cov = CircleCoverage(rx + 0.5f, ry + 0.5f, (float)(img.width - radius), cy, (float)radius);
            if (cov == 255)
                dst[xx] = src[rx];
            else if (cov > 0)
                BlendPixel(dst + xx, src[rx], cov);
        }
    }
}

void Canvas::FillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t argb)
{
    // 4x vertical supersampling per row for smooth edges
    int minY = std::max(std::min({y0, y1, y2}), clip_.y);
    int maxY = std::min(std::max({y0, y1, y2}), clip_.y + clip_.h - 1);
    float px[3] = {(float)x0, (float)x1, (float)x2}, py[3] = {(float)y0, (float)y1, (float)y2};
    std::vector<int> cover;
    for (int y = minY; y <= maxY; y++)
    {
        int minX = std::max(std::min({x0, x1, x2}) - 1, clip_.x);
        int maxX = std::min(std::max({x0, x1, x2}) + 1, clip_.x + clip_.w - 1);
        if (minX > maxX)
            continue;
        cover.assign(maxX - minX + 1, 0);
        for (int s = 0; s < 4; s++)
        {
            float sy = y + (s + 0.5f) / 4;
            float xs[3];
            int n = 0;
            for (int e = 0; e < 3; e++)
            {
                float ax = px[e], ay = py[e], bx = px[(e + 1) % 3], by = py[(e + 1) % 3];
                if ((ay <= sy && by > sy) || (by <= sy && ay > sy))
                    xs[n++] = ax + (sy - ay) * (bx - ax) / (by - ay);
            }
            if (n < 2)
                continue;
            float l = std::min(xs[0], xs[1]), r = std::max(xs[0], xs[1]);
            for (int x = minX; x <= maxX; x++)
            {
                float a = std::max(l, (float)x), b = std::min(r, (float)x + 1);
                if (b > a)
                    cover[x - minX] += (int)((b - a) * 64);
            }
        }
        uint32_t* row = pixels_ + (size_t)y * stride_;
        for (int x = minX; x <= maxX; x++)
        {
            int c = std::min(255, cover[x - minX] * 255 / 256);
            if (c > 0)
                BlendPixel(row + x, argb, c);
        }
    }
}

// ---------------------------------------------------------------------------
// Font

bool Font::Load(const std::string& path)
{
    std::string data;
    if (!storage::ReadFile(path, data))
        return false;
    data_.assign(data.begin(), data.end());
    auto info = std::make_shared<stbtt_fontinfo>();
    if (!stbtt_InitFont(info.get(), data_.data(), stbtt_GetFontOffsetForIndex(data_.data(), 0)))
        return false;
    info_ = info;
    return true;
}

int Font::Ascent(int size)
{
    stbtt_fontinfo* info = (stbtt_fontinfo*)info_.get();
    if (!info)
        return size;
    int ascent, descent, gap;
    stbtt_GetFontVMetrics(info, &ascent, &descent, &gap);
    return (int)(ascent * stbtt_ScaleForPixelHeight(info, (float)size));
}

const Font::Glyph& Font::GetGlyph(uint32_t cp, int size)
{
    uint64_t key = ((uint64_t)size << 32) | cp;
    auto it = cache_.find(key);
    if (it != cache_.end())
        return it->second;
    Glyph g;
    stbtt_fontinfo* info = (stbtt_fontinfo*)info_.get();
    if (info)
    {
        float scale = stbtt_ScaleForPixelHeight(info, (float)size);
        int index = stbtt_FindGlyphIndex(info, (int)cp);
        bool invisible = cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F) || (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0xE0000);
        if (index == 0 && invisible)
            return cache_.emplace(key, Glyph()).first->second; // emoji and joiners: draw nothing
        if (index == 0 && cp > 0x7F)
            index = stbtt_FindGlyphIndex(info, '?'); // not in the font (e.g. CJK)
        int adv, lsb;
        stbtt_GetGlyphHMetrics(info, index, &adv, &lsb);
        g.advance = (int)std::lround(adv * scale);
        int x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBox(info, index, scale, scale, &x0, &y0, &x1, &y1);
        g.w = x1 - x0;
        g.h = y1 - y0;
        g.xoff = x0;
        g.yoff = y0;
        if (g.w > 0 && g.h > 0)
        {
            g.alpha.resize((size_t)g.w * g.h);
            stbtt_MakeGlyphBitmap(info, g.alpha.data(), g.w, g.h, g.w, scale, scale, index);
        }
    }
    if (cache_.size() > 6000)
        cache_.clear();
    return cache_.emplace(key, std::move(g)).first->second;
}

int Font::Kern(uint32_t a, uint32_t b, int size)
{
    stbtt_fontinfo* info = (stbtt_fontinfo*)info_.get();
    if (!info || !info->kern)
        return 0;
    return (int)std::lround(stbtt_GetCodepointKernAdvance(info, (int)a, (int)b) * stbtt_ScaleForPixelHeight(info, (float)size));
}

int Font::Measure(const std::string& text, int size)
{
    int w = 0;
    uint32_t prev = 0;
    for (uint32_t cp : util::DecodeUtf8(text))
    {
        if (prev)
            w += Kern(prev, cp, size);
        w += GetGlyph(cp, size).advance;
        prev = cp;
    }
    return w;
}

std::string Font::EllipsizeToWidth(const std::string& text, int size, int maxWidth)
{
    if (Measure(text, size) <= maxWidth)
        return text;
    static const std::string ellipsis = "\xE2\x80\xA6";
    int ew = Measure(ellipsis, size);
    std::vector<uint32_t> cps = util::DecodeUtf8(text);
    // byte offsets of each code point
    std::vector<size_t> offsets;
    size_t pos = 0;
    while (pos < text.size())
    {
        offsets.push_back(pos);
        unsigned char c = text[pos];
        pos += (c < 0x80) ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
    }
    int w = 0;
    size_t keep = 0;
    for (size_t i = 0; i < cps.size() && i < offsets.size(); i++)
    {
        int gw = GetGlyph(cps[i], size).advance;
        if (w + gw + ew > maxWidth)
            break;
        w += gw;
        keep = i + 1;
    }
    std::string cut = keep < offsets.size() ? text.substr(0, offsets[keep]) : text;
    while (!cut.empty() && cut.back() == ' ')
        cut.pop_back();
    return cut + ellipsis;
}

int Font::Draw(Canvas& c, const std::string& input, int x, int baseline, int size, uint32_t color, int maxWidth)
{
    std::string text = maxWidth > 0 ? EllipsizeToWidth(input, size, maxWidth) : input;
    int pen = x;
    uint32_t prev = 0;
    Rect clip = c.clip_;
    uint32_t rgb = color & 0xFFFFFF;
    uint32_t alpha = color >> 24;
    for (uint32_t cp : util::DecodeUtf8(text))
    {
        if (prev)
            pen += Kern(prev, cp, size);
        const Glyph& g = GetGlyph(cp, size);
        int gx = pen + g.xoff, gy = baseline + g.yoff;
        for (int row = 0; row < g.h; row++)
        {
            int yy = gy + row;
            if (yy < clip.y || yy >= clip.y + clip.h)
                continue;
            uint32_t* dst = c.pixels_ + (size_t)yy * c.stride_;
            const uint8_t* a = g.alpha.data() + (size_t)row * g.w;
            for (int col = 0; col < g.w; col++)
            {
                int xx = gx + col;
                if (a[col] == 0 || xx < clip.x || xx >= clip.x + clip.w)
                    continue;
                uint32_t cov = a[col] * alpha / 255;
                if (cov >= 255)
                    dst[xx] = 0xFF000000 | rgb;
                else if (cov)
                    dst[xx] = Lerp(dst[xx], rgb, cov + (cov >> 7));
            }
        }
        pen += g.advance;
        prev = cp;
    }
    return pen - x;
}

std::vector<std::string> Font::Wrap(const std::string& text, int size, int maxWidth, int maxLines)
{
    std::vector<std::string> lines;
    size_t newline = text.find('\n');
    if (newline != std::string::npos)
    {
        // wrap each paragraph separately; an empty paragraph is a blank line
        size_t start = 0;
        while (start <= text.size() && (int)lines.size() < maxLines)
        {
            size_t end = text.find('\n', start);
            if (end == std::string::npos)
                end = text.size();
            std::string para = text.substr(start, end - start);
            if (para.empty())
                lines.push_back("");
            else
                for (auto& l : Wrap(para, size, maxWidth, maxLines - (int)lines.size()))
                    lines.push_back(l);
            start = end + 1;
        }
        return lines;
    }
    std::string current;
    size_t i = 0;
    while (i <= text.size())
    {
        size_t sp = text.find(' ', i);
        if (sp == std::string::npos)
            sp = text.size();
        std::string word = text.substr(i, sp - i);
        std::string candidate = current.empty() ? word : current + " " + word;
        if (!current.empty() && Measure(candidate, size) > maxWidth)
        {
            if ((int)lines.size() >= maxLines - 1)
            {
                // the rest goes on the last line, ellipsized
                lines.push_back(EllipsizeToWidth(current + " " + text.substr(i), size, maxWidth));
                return lines;
            }
            lines.push_back(EllipsizeToWidth(current, size, maxWidth));
            current = word;
        }
        else
        {
            current = candidate;
        }
        i = sp + 1;
    }
    if (!current.empty())
        lines.push_back(Measure(current, size) > maxWidth ? EllipsizeToWidth(current, size, maxWidth) : current);
    return lines;
}
