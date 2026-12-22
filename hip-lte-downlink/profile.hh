#pragma once
#include <cmath>
#include <cstdint>

namespace lte
{
constexpr int inputBytes = 4685, payloadBytes = 4587, wireBytes = 275760,
              rgbBytes = 201600;
constexpr int carriers = 1200, plane = 14 * carriers, samples = 4 * plane;
constexpr int codeBlockMax = 6144, turboChunkBits = 8, turboMaxThreads = 768;
constexpr int crcTileBytes = 128, tiles = (payloadBytes + 127) / 128;
constexpr int dataRe = 12800, capacity = 6 * dataRe, blocks = 6;
struct IQ
{
    float re, im;
};
struct Qpp
{
    int k, f1, f2;
};
constexpr Qpp qpp[] = {
#include "tables/qpp.inc"
};
constexpr int tbs[][100] = {
#include "tables/tbs.inc"
};
static_assert(tbs[17][99] == 8 * payloadBytes);
struct Segmentation
{
    int count, small, large, lower, filler;
};
// B includes CRC24A. The supported grant uses equal blocks with no filler.
__host__ __device__ constexpr Segmentation
segment(int b)
{
    int c = b <= 6144 ? 1 : (b + 6119) / 6120;
    int total = b + (c > 1 ? 24 * c : 0);
    int i = 0;
    while (qpp[i].k * c < total) {
        ++i;
    }
    int hi = qpp[i].k, lo = c == 1 ? 0 : qpp[i - 1].k;
    int lower = (hi * c - total) / (hi - lo);
    return {c, lo, hi, lower, hi * c - total - lower * (hi - lo)};
}
constexpr auto layout = segment(payloadBytes * 8 + 24);
static_assert(layout.count == blocks && !layout.lower && !layout.filler &&
              layout.large == codeBlockMax);
constexpr Qpp interleaver = qpp[187];
static_assert(interleaver.k == codeBlockMax);

__host__ __device__ inline int
quantize(float v)
{
    return int(roundf(fmaxf(-32768.f, fminf(32767.f, v * 16384.f))));
}
__host__ __device__ inline unsigned
le16(const uint8_t *p)
{
    return p[0] | unsigned(p[1]) << 8;
}
__host__ __device__ inline unsigned
le32(const uint8_t *p)
{
    return le16(p) | (le16(p + 2) << 16);
}

struct Grant
{
    int pci, time, cfi, rnti, start, n, mcs, pid, ndi, rv, aggregation, cce,
        bytes, qm, offset, count;
    unsigned mib;
};
// Fixed record sizes let both readers reject malformed lengths before
// following any offset. Host additionally checks all four record CRCs.
__host__ __device__ inline bool
parse(const uint8_t *d, Grant &g)
{
    if (le32(d) != 0x4445544c || le16(d + 4) != 1 || le32(d + 6) != 0x80001 ||
        le32(d + 10) != 0 || le32(d + 18) != 1 || le32(d + 26) != 0xc0002 ||
        le32(d + 30) != 1 || le32(d + 42) != 0x10000 ||
        le32(d + 50) != 0x180004 || le32(d + 54) != 2 || le32(d + 58) != 3 ||
        le16(d + 86) != 5 || le32(d + 90) != 3) {
        return false;
    }
    g.pci = le16(d + 14);
    g.time = le16(d + 34);
    g.cfi = le16(d + 36);
    g.mib = le32(d + 38);
    g.rnti = le16(d + 62);
    g.start = le16(d + 64);
    g.n = le16(d + 66);
    g.mcs = le16(d + 68);
    g.pid = le16(d + 70);
    g.ndi = le16(d + 72);
    g.rv = le16(d + 74);
    g.aggregation = le16(d + 76);
    g.cce = le16(d + 78);
    g.bytes = le16(d + 80);
    g.offset = 94;
    g.qm = g.mcs < 10 ? 2 : g.mcs < 17 ? 4 : 6;
    g.count = (8 * g.bytes + 24 + 6119) / 6120;
    return g.pci == 42 && le16(d + 16) == 4 && g.time == 2 && g.cfi == 2 &&
           g.mib == 0xa80000 && g.rnti == 4660 && g.start == 0 && g.n == 100 &&
           g.mcs == 19 && g.pid == 2 && g.ndi == 1 && g.rv == 0 &&
           g.aggregation == 8 && g.cce == 24 && g.bytes == payloadBytes &&
           int(le16(d + 88)) == g.bytes && g.count == blocks;
}
} // namespace lte
