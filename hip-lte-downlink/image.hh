#pragma once
#include "verify.hh"

namespace lte
{
// Five vertical columns per glyph, low bit at top. Keep labels available
// on both simulator images without a font installation or graphics library.
inline void
render(const Grid &grid, const Byte *rgb)
{
    constexpr int width = 1680, height = 1504, stride = (width * 3 + 3) & ~3;
    constexpr int top = 256, step = 26;
    constexpr Rgb bg = {12, 20, 32}, ink = {232, 240, 246},
                  muted = {145, 169, 194}, aqua = {82, 222, 204},
                  rule = {58, 78, 101};
    Bytes bmp(54 + stride * height);
    auto field = [&](int i, unsigned x) {
        for (int j = 0; j < 4; j++) {
            bmp[i + j] = x >> (8 * j);
        }
    };
    bmp[0] = 'B';
    bmp[1] = 'M';
    field(2, bmp.size());
    field(10, 54);
    field(14, 40);
    field(18, width);
    field(22, height);
    bmp[26] = 1;
    bmp[28] = 24;
    field(34, height * stride);
    auto dot = [&](int x, int y, Rgb c) {
        int i = 54 + stride * (height - 1 - y) + 3 * x;
        bmp.at(i) = c[2];
        bmp.at(i + 1) = c[1];
        bmp.at(i + 2) = c[0];
    };
    auto rect = [&](int x, int y, int w, int h, Rgb c) {
        for (int i = 0; i < h; i++) {
            for (int j = 0; j < w; j++) {
                dot(x + j, y + i, c);
            }
        }
    };
    auto label = [&](int x, int y, const std::string &str, int z, Rgb color) {
        static constexpr char chars[] =
            "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+-. /";
        static constexpr Byte font[][5] = {
            {62, 81, 73, 69, 62},  {0, 66, 127, 64, 0},
            {66, 97, 81, 73, 70},  {33, 65, 69, 75, 49},
            {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57},
            {60, 74, 73, 73, 48},  {1, 113, 9, 5, 3},
            {54, 73, 73, 73, 54},  {6, 73, 73, 41, 30},
            {126, 9, 9, 9, 126},   {127, 73, 73, 73, 54},
            {62, 65, 65, 65, 34},  {127, 65, 65, 34, 28},
            {127, 73, 73, 73, 65}, {127, 9, 9, 9, 1},
            {62, 65, 73, 73, 122}, {127, 8, 8, 8, 127},
            {0, 65, 127, 65, 0},   {32, 64, 65, 63, 1},
            {127, 8, 20, 34, 65},  {127, 64, 64, 64, 64},
            {127, 2, 12, 2, 127},  {127, 4, 8, 16, 127},
            {62, 65, 65, 65, 62},  {127, 9, 9, 9, 6},
            {62, 65, 81, 33, 94},  {127, 9, 25, 41, 70},
            {70, 73, 73, 73, 49},  {1, 1, 127, 1, 1},
            {63, 64, 64, 64, 63},  {31, 32, 64, 32, 31},
            {63, 64, 56, 64, 63},  {99, 20, 8, 20, 99},
            {7, 8, 112, 8, 7},     {97, 81, 73, 69, 67},
            {8, 8, 62, 8, 8},      {8, 8, 8, 8, 8},
            {0, 96, 96, 0, 0},     {},
            {32, 16, 8, 4, 2}};
        for (char ch : str) {
            auto glyph = std::strchr(chars, ch);
            require(glyph != nullptr, "unknown glyph");
            for (int i = 0; i < 5; i++) {
                for (int j = 0; j < 7; j++) {
                    if (font[glyph - chars][i] & (1 << j)) {
                        rect(x + z * i, y + z * j, z, z, color);
                    }
                }
            }
            x += 6 * z;
        }
    };
    rect(0, 0, width, height, bg);
    label(64, 39, "LTE DOWNLINK", 5, ink);
    label(66, 102, "20 MHZ  /  100 PRB  /  64-QAM  /  TM2", 2, aqua);
    label(66, 139, "PCI 42  /  FRAME 0  /  SUBFRAME 2", 2, muted);
    label(620, 41, "IQ PHASE", 2, ink);
    label(620, 113, "MAGNITUDE", 2, ink);
    for (int i = 0; i < 320; i++) {
        double phase = 2 * acos(-1.) * i / 320;
        rect(762 + i, 37, 1, 22, palette(cos(phase), sin(phase)));
        rect(762 + i, 109, 1, 22, palette(1.5 * i / 319, 0));
    }
    label(762, 70, "0     90    180    270   360", 2, muted);
    label(762, 142, "0       0.5      1.0     1.5", 2, muted);
    label(1170, 63, "PORT IQ", 2, ink);
    label(1170, 100, "73 VALUES", 2, aqua);
    label(1170, 134, "ZERO IS BLACK", 2, muted);
    int cx = 1512, cy = 102;
    rect(cx - 87, cy, 175, 1, rule);
    rect(cx, cy - 87, 1, 175, rule);
    label(cx + 94, cy - 5, "I", 2, ink);
    label(cx - 6, 2, "Q", 2, ink);
    std::set<Pair> seen;
    for (int i = 0; i < samples; i++) {
        auto v = grid[i];
        if (!seen.insert(v).second) {
            continue;
        }
        int x = cx + std::lround(69. * v.first / 16384),
            y = cy - std::lround(69. * v.second / 16384);
        auto a = rgb + pixelIndex(i);
        for (int u = -4; u <= 4; u++) {
            for (int w = -4; w <= 4; w++) {
                int d = u * u + w * w;
                if (d <= 16) {
                    dot(x + u, y + w, d > 10 ? muted : Rgb{a[0], a[1], a[2]});
                }
            }
        }
    }
    rect(64, 193, 1550, 1, rule);
    label(16, 231, "PRB", 2, muted);
    for (int p = 0; p < 4; p++) {
        int left = 68 + 391 * p;
        label(left, 206, "P" + std::to_string(p), 2, aqua);
        label(left + 73, 206, "SLOT 0", 2, muted);
        label(left + 256, 206, "SLOT 1", 2, muted);
        for (int l = 0; l < 14; l++) {
            int x = left + l * step + (l >= 7 ? 4 : 0);
            label(x + (l < 10 ? 8 : 2), 231, std::to_string(l), 2, ink);
            for (int row = 0; row < 1200; row++) {
                auto a = rgb + 3 * (56 * row + 14 * p + l);
                rect(x, top + row + (row >= 600 ? 4 : 0), step - 1, 1,
                     {a[0], a[1], a[2]});
            }
        }
        for (int j = 0; j <= 100; j++) {
            int y = top + 12 * j + (j >= 50 ? 4 : 0);
            rect(left - (j % 10 ? 6 : 11), y, j % 10 ? 4 : 9, 1,
                 j % 10 ? rule : ink);
            if (!p && j < 100 && (j % 10 == 0 || j == 99)) {
                label(17, y + (j == 99 ? -1 : 2), std::to_string(99 - j), 2,
                      muted);
            }
        }
        rect(left, top + 601, 367, 1, aqua);
    }
    label(1617, top + 582, "+1", 2, ink);
    label(1617, top + 609, "-1", 2, ink);
    label(10, top + 582, "DC", 2, aqua);
    label(68, 1476,
          "14 OFDM SYMBOLS PER PORT    /    1200 SUBCARRIERS    /    15 KHZ "
          "SPACING",
          2, muted);
    label(1398, 1476, "IQ16   /   1 MS", 2, aqua);
    save("grid.bmp", bmp.data(), bmp.size());
}
} // namespace lte
