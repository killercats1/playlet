#pragma once

#include <string>
#include <vector>

#include "canvas.h"

// QR codes, made with Project Nayuki's QR Code generator (MIT, third_party/qrcodegen).
namespace qr
{
struct Code
{
    int size = 0;               // modules per side; 0 if the text didn't fit
    std::vector<bool> modules;  // size * size, true = dark
    bool Dark(int x, int y) const { return modules[(size_t)y * size + x]; }
};

Code Make(const std::string& text);
// Draws it with a white quiet zone, `box` pixels square at (x, y).
void Draw(Canvas& c, const Code& code, int x, int y, int box);
} // namespace qr
