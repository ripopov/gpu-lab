#pragma once
#include "coding.hh"

namespace lte
{
__device__ inline uint16_t
swap16(uint16_t v)
{
    return (v >> 8) | (v << 8);
}
// Constant halfwords in network byte order. The first 15 lanes fill a
// U-plane header. C-plane additionally includes the section and padding.
__device__ __constant__ uint16_t headers[2][30] = {
    {2, 0, 512, 2, 0, 256, 0xfeae, 0x10, 0xbc04, 0, 0x8000, 0x90, 0, 0,
     0x1900},
    {2, 0, 512, 2, 0, 256, 0xfeae, 0x210, 0x1400, 0, 0x8000, 0x90, 0, 257, 0,
     0, 0x6400, 0xfeff}};
__global__ void
packFronthaul(State *s, uint8_t *wire, bool parallel)
{
    int f = blockIdx.x, t = threadIdx.x;
    if (s->error) {
        if (!f && !t) {
            wire[0] = 0xff;
        }
        return;
    }
    bool c = f < 4;
    int u = c ? 0 : f - 4;
    int l = u / 16, p = c ? f : u / 4 % 4, r = u % 4;
    uint8_t *frame = wire + (c ? 60 * f : 240 + 1230 * u);
    if (parallel) {
        if (t < (c ? 30 : 15)) {
            int time = s->grant.time;
            int v = headers[c][t];
            if (t == 9) {
                v += p << 8;
            }
            if (t == 10) {
                v += 4 * l + r;
            }
            if (t == 11) {
                v += time / 10 << 8;
            }
            if (t == 12) {
                v += (time % 10 << 4) + (l << 8);
            }
            if (t == 14) {
                v += 25 * r;
            }
            reinterpret_cast<uint16_t *>(frame)[t] = v;
        }
    } else if (!t) {
        int time = s->grant.time;
        // Network-order fields. Keep the sequence and time separate to
        // avoid a scalar read-modify-write on packed header bytes.
        auto h = reinterpret_cast<volatile uint16_t *>(frame);
        h[0] = 2;
        h[1] = 0;
        h[2] = 512;
        h[3] = 2;
        h[4] = 0;
        h[5] = 256;
        h[6] = 0xfeae;
        h[7] = c ? 0x210 : 0x10;
        h[8] = c ? 0x1400 : 0xbc04;
        h[9] = p << 8;
        h[10] = 0x8000 + 4 * l + r;
        h[11] = 0x90 + (time / 10 << 8);
        h[12] = (time % 10 << 4) + (l << 8);
        h[13] = c ? 257 : 0;
        h[14] = c ? 0 : 0x1900 + 25 * r;
        if (c) {
            h[15] = 0;
            h[16] = 0x6400;
            h[17] = 0xfeff;
            for (int i = 18; i < 30; i++) {
                h[i] = 0;
            }
        }
    }
    if (c || t >= 300) {
        return;
    }
    IQ v = s->grid[plane * p + l * 1200 + r * 300 + t];
    auto iq = reinterpret_cast<uint16_t *>(frame + 30);
    iq[2 * t] = swap16(quantize(v.re));
    iq[2 * t + 1] = swap16(quantize(v.im));
}

__device__ inline int
channel(float h, float v)
{
    float sat = fminf(2.f, fmaxf(1.f, fabsf(h - 3.f)));
    return int(255.f * v * (.8f * sat - .6f) + .5f);
}
__device__ inline unsigned
color(const uint8_t *wire, int x, int k)
{
    int p = x / 14, l = x % 14, u = 16 * l + 4 * p + k / 300;
    auto iq = reinterpret_cast<const uint16_t *>(wire + 270 + 1230 * u) +
              2 * (k % 300);
    float a = int16_t(swap16(iq[0])) / 16384.f,
          b = int16_t(swap16(iq[1])) / 16384.f;
    if (a == 0 && b == 0) {
        return 0;
    }
    float ax = fabsf(a), ay = fabsf(b);
    float h = atanf(fminf(ax, ay) / fmaxf(ax, ay)) * 0.95492965855f;
    if (ay > ax) {
        h = 1.5f - h;
    }
    if (a < 0) {
        h = 3.f - h;
    }
    if (b < 0) {
        h = 6.f - h;
    }
    float v = fmaxf(.08f, 1.f - expf(-1.5f * sqrtf(a * a + b * b)));
    return channel(h, v) | (channel(h < 2 ? h + 4 : h - 2, v) << 8) |
           (channel(h < 4 ? h + 2 : h - 4, v) << 16);
}
__device__ inline void
pixel(uint8_t *rgb, int x, int k, unsigned c)
{
    int i = 3 * ((1199 - k) * 56 + x);
    rgb[i] = c;
    rgb[i + 1] = c >> 8;
    rgb[i + 2] = c >> 16;
}
template <bool Tiled>
__global__ void
fronthaulToRgb(const uint8_t *wire, uint8_t *rgb)
{
    int t = threadIdx.x;
    if constexpr (Tiled) {
        __shared__ unsigned tile[8][33];
        int k = 32 * (blockIdx.x / 7), x = 8 * (blockIdx.x % 7);
        int row = k + t % 32;
        if (row < 1200) {
            tile[t / 32][t % 32] = color(wire, x + t / 32, row);
        }
        __syncthreads();
        if (k + t / 8 < 1200) {
            pixel(rgb, x + t % 8, k + t / 8, tile[t % 8][t / 8]);
        }
    } else {
        int i = blockIdx.x * 256 + t;
        if (i < samples) {
            pixel(rgb, i / 1200, i % 1200, color(wire, i / 1200, i % 1200));
        }
    }
}
__global__ void
inject(uint8_t *wire)
{
    // Change the first U-plane I component by one full unit before rendering.
    wire[270] ^= 0x40;
}
} // namespace lte
