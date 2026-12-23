#include "qr.h"

// The library is C written to also compile as C++; it's built here as part of this file.
#include "../../third_party/qrcodegen/qrcodegen.c"

namespace qr
{
Code Make(const std::string& text)
{
    Code out;
    std::vector<uint8_t> buffer(qrcodegen_BUFFER_LEN_MAX), temp(qrcodegen_BUFFER_LEN_MAX);
    if (!qrcodegen_encodeText(text.c_str(), temp.data(), buffer.data(), qrcodegen_Ecc_MEDIUM, qrcodegen_VERSION_MIN,
                              qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return out;
    out.size = qrcodegen_getSize(buffer.data());
    out.modules.resize((size_t)out.size * out.size);
    for (int y = 0; y < out.size; y++)
        for (int x = 0; x < out.size; x++)
            out.modules[(size_t)y * out.size + x] = qrcodegen_getModule(buffer.data(), x, y);
    return out;
}

void Draw(Canvas& c, const Code& code, int x, int y, int box)
{
    c.FillRoundRect(x, y, box, box, 16, 0xFFFFFFFF);
    if (code.size == 0)
        return;
    int total = code.size + 8; // 4 modules of quiet zone each side
    int cell = box / total;
    if (cell < 1)
        return;
    int ox = x + (box - cell * code.size) / 2, oy = y + (box - cell * code.size) / 2;
    for (int my = 0; my < code.size; my++)
        for (int mx = 0; mx < code.size; mx++)
            if (code.Dark(mx, my))
                c.FillRect(ox + mx * cell, oy + my * cell, cell, cell, 0xFF000000);
}
} // namespace qr
