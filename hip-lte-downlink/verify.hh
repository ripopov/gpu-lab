#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "profile.hh"

namespace lte
{
using Byte = uint8_t;
using Bytes = std::vector<Byte>;
using Pair = std::pair<int, int>;
using Rgb = std::array<Byte, 3>;
using Grid = std::vector<Pair>;
inline void
require(bool test, const std::string &reason)
{
    if (!test) {
        throw std::runtime_error(reason);
    }
}
inline Bytes
read(const std::string &name, size_t n)
{
    std::ifstream f(name, std::ios::binary);
    Bytes bytes(n);
    require(f.read(reinterpret_cast<char *>(bytes.data()), n) &&
                f.peek() == EOF,
            "missing or wrong length: " + name);
    return bytes;
}
inline void
save(const std::string &name, const Byte *p, size_t n)
{
    std::ofstream f(name, std::ios::binary);
    f.write(reinterpret_cast<const char *>(p), n);
    f.close();
    require(bool(f), "write failed: " + name);
}
inline void
checkInput(const Bytes &raw)
{
    Grant g{};
    require(raw.size() == inputBytes && parse(raw.data(), g),
            "unsupported LTED v1 subframe or grant");
    size_t pos = 6;
    for (int id = 0; id < 4; id++) {
        size_t end = pos + 8 + le16(&raw.at(pos + 2));
        require(end + 4 <= raw.size(), "record overrun");
        unsigned crc = ~0u;
        for (; pos < end; pos++) {
            crc ^= raw[pos];
            for (int i = 0; i < 8; i++) {
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
            }
        }
        require(~crc == le32(&raw[pos]),
                "CRC32 mismatch in record " + std::to_string(id));
        pos += 4;
    }
    require(pos == raw.size(), "trailing input");
}
inline Grid
decode(const Byte *wire, size_t size)
{
    Grid grid(samples);
    std::vector<bool> seen(samples);
    size_t pos = 0;
    for (int f = 0; f < 228; f++) {
        bool c = f < 4;
        auto check = [&](bool ok) {
            if (!ok) {
                throw std::runtime_error("invalid Ethernet frame " +
                                         std::to_string(f));
            }
        };
        check(pos + 30 <= size);
        const Byte *h = wire + pos;
        auto word = [](const Byte *p) { return 256 * p[0] + p[1]; };
        constexpr Byte prefix[] = {2, 0, 0, 0, 0,   2,   2, 0,
                                   0, 0, 0, 1, 174, 254, 16};
        check(!memcmp(h, prefix, sizeof prefix) && h[15] == (c ? 2 : 0));
        int length = word(h + 16), port = word(h + 18), l = h[25];
        check(length == (c ? 20 : 1212) && port < 4 && h[21] == 128 &&
              word(h + 22) == 0x9000 && h[24] == 32);
        pos += std::max(60, 18 + length);
        check(pos <= size);
        if (c) {
            constexpr Byte section[] = {1, 1,   0,   0,   0, 0,
                                        0, 100, 255, 254, 0, 0};
            check(port == f && !h[20] && !l && !memcmp(h + 26, section, 12));
            for (int i = 38; i < 60; i++) {
                check(!h[i]);
            }
            continue;
        }
        int start = word(h + 28) >> 8, count = h[29];
        check(!word(h + 26) && l < 14 && count == 25 && start % 25 == 0 &&
              start + count <= 100);
        check(f - 4 == (l * 4 + port) * 4 + start / 25 &&
              h[20] == l * 4 + start / 25);
        auto data = h + 30;
        for (int k = start * 12; k < (start + count) * 12; k++, data += 4) {
            int idx = (port * 14 + l) * 1200 + k;
            check(!seen[idx]);
            seen[idx] = true;
            grid[idx] = {int16_t(word(data)), int16_t(word(data + 2))};
        }
    }
    require(pos == size && std::all_of(seen.begin(), seen.end(),
                                       [](bool v) { return v; }),
            "invalid frame coverage");
    return grid;
}
inline int
pixelIndex(int i)
{
    return 3 * (56 * (1199 - i % 1200) + i / 1200);
}
inline Rgb
palette(double a, double b)
{
    if (!a && !b) {
        return {};
    }
    double h = atan2(b, a) * 3 / acos(-1.);
    if (h < 0) {
        h += 6;
    }
    double v = std::max(.08, 1. - exp(-1.5 * hypot(a, b)));
    double c = .8 * v, x = c * (1 - std::abs(fmod(h, 2.) - 1)), m = v - c;
    double sectors[][3] = {{c, x, 0}, {x, c, 0}, {0, c, x},
                           {0, x, c}, {x, 0, c}, {c, 0, x}};
    Rgb result;
    for (int j = 0; j < 3; j++) {
        result[j] = std::lround(255 * (m + sectors[int(h) % 6][j]));
    }
    return result;
}
struct Reference
{
    Bytes raw, wire, rgb;
    std::vector<IQ> floats;
    Grid grid;
    explicit Reference(const std::string &dir)
    {
        raw = read(dir + "/input.macdump", inputBytes);
        checkInput(raw);
        const auto path = dir + "/reference/";
        wire = read(path + "fronthaul.bin", wireBytes);
        grid = decode(wire.data(), wire.size());
        rgb = read(path + "grid.rgb", rgbBytes);
        Bytes buf = read(path + "grid", samples * 8);
        floats.resize(samples);
        for (int i = 0; i < samples; i++) {
            auto get = [&](int off) {
                unsigned u = le32(buf.data() + 8 * i + off);
                float v;
                memcpy(&v, &u, 4);
                require(std::isfinite(v), "nonfinite reference");
                return v;
            };
            floats[i] = {get(0), get(4)};
            auto q = [](double v) {
                return int(std::round(std::clamp(16384 * v, -32768., 32767.)));
            };
            require(grid[i] == Pair(q(floats[i].re), q(floats[i].im)),
                    "reference quantization mismatch");
        }
        require(std::count(grid.begin(), grid.end(), Pair{}) == 38592 &&
                    std::set<Pair>(grid.begin(), grid.end()).size() == 73,
                "bad reference distribution");
    }
};
inline Grid
verify(const Reference &ref, const Byte *wire, const Byte *rgb, int tolerance)
{
    auto grid = decode(wire, wireBytes);
    int strict = 0, bad = 0, colorErrors = 0, maxColor = 0;
    for (int p = 0; p < 4; p++) {
        double sum = 0;
        int peak = 0, mismatch = 0, failed = 0;
        for (int i = p * plane; i < (p + 1) * plane; i++) {
            auto [a, b] = grid[i];
            auto [r, q] = ref.grid[i];
            auto component = [&](int got, int target, float v) {
                int e = abs(got - target);
                sum += double(e) * e;
                peak = std::max(peak, e);
                double scaled = std::clamp(16384. * v, -32768., 32767.);
                return e > tolerance || fabs(got - scaled) > tolerance + .5 ||
                       (!target && got != 0);
            };
            bool fail = component(a, r, ref.floats[i].re);
            fail |= component(b, q, ref.floats[i].im);
            if (a != r || b != q) {
                if (!strict) {
                    int k = i % 1200, l = i / 1200 % 14;
                    printf("First IQ difference packet=%d port=%d symbol=%d "
                           "k=%d expected=(%d,%d) actual=(%d,%d)\n",
                           4 + 16 * l + 4 * p + k / 300, p, l, k, r, q, a, b);
                }
                strict++;
                mismatch++;
            }
            failed += fail;
            int off = pixelIndex(i);
            auto expected = palette(a / 16384., b / 16384.);
            for (int j = 0; j < 3; j++) {
                int e = abs(rgb[off + j] - expected[j]);
                if (a == r && b == q) {
                    e = std::max(e, abs(rgb[off + j] - ref.rgb[off + j]));
                }
                maxColor = std::max(e, maxColor);
                if (e > ((a || b) ? 1 : 0)) {
                    if (!colorErrors) {
                        printf("First RGB difference RE=%d channel=%d got=%d "
                               "expected=%d\n",
                               i, j, rgb[off + j], expected[j]);
                    }
                    colorErrors++;
                }
            }
        }
        bad += failed;
        printf("PORT %d %d %.10g %d %d\n", p, peak, sqrt(sum / (2 * plane)),
               mismatch, failed);
    }
    printf("VERIFY %d %d %d %d %zu %zu\n", strict, bad, colorErrors, maxColor,
           std::set<Pair>(grid.begin(), grid.end()).size(),
           size_t(std::count(grid.begin(), grid.end(), Pair{})));
    require(!bad && !colorErrors, "IQ or RGB verification failed");
    return grid;
}
} // namespace lte
