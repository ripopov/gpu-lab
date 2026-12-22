#pragma once
#include "coding.hh"

namespace lte
{
__device__ inline bool
pilotSymbol(int l)
{
    return l % 7 == 0 || l % 7 == 1 || l % 7 == 4;
}

__global__ void
clearGrid(State *s)
{
    int i = blockDim.x * blockIdx.x + threadIdx.x;
    if (i < samples) {
        s->grid[i] = {0, 0};
    }
}

__global__ void
pilots(State *s)
{
    int l = blockIdx.x, j = threadIdx.x;
    if (s->error || !pilotSymbol(l) || j >= 200) {
        return;
    }
    const auto &g = s->grant;
    int slot = 2 * (g.time % 10) + l / 7, sym = l % 7;
    int seed = (1024 * (7 * (slot + 1) + sym + 1) + 1) * (2 * g.pci + 1);
    constexpr float norm = 0.7071067811865475f;
    IQ x = {gold(seed, 2 * j + 20) ? -norm : norm,
            gold(seed, 2 * j + 21) ? -norm : norm};
    for (int t = 0; t < 2; t++) {
        int p = (sym == 1 ? 2 : 0) + t;
        int shift =
            (g.pci + 3 * (t ^ (sym == 1 ? slot % 2 : int(sym == 4)))) % 6;
        s->grid[plane * p + l * carriers + 6 * j + shift] = x;
    }
}

// Exclusive rank within a wave and counts for the workgroup scan.
__device__ inline int
rankInWave(bool take, int *counts)
{
    int lane = threadIdx.x % 64;
    auto mask = __ballot(take);
    if (!lane) {
        counts[threadIdx.x / 64] = __popcll(mask);
    }
    return __popcll(mask & ((1ull << lane) - 1));
}

// Both control symbols contain two sparse REGs per PRB. Reserve four
// PCFICH and 13x3 PHICH REGs in symbol 0 before PDCCH interleaving.
__device__ inline bool
reserved(int t, int pci)
{
    int rank = t;
    for (int i = 0; i < 4; i++) {
        int f = (pci + 50 * i) % 200;
        if (t == f) {
            return true;
        }
        rank -= f < t;
    }
    for (int i = 0; i < 3; i++) {
        if ((196 + rank - pci - 196 * i / 3 + 196) % 196 < 13) {
            return true;
        }
    }
    return false;
}
__device__ inline int
controlAt(int reg, int j)
{
    // In this PCI profile, carriers 0 and 3 of each sextet carry CRS.
    return reg + 1 + j + j / 2;
}
__device__ inline int
column(int n, int index)
{
    int pad = (-n) & 31, col = reverse5(((index + pad) & 31) ^ 1);
    int rank = (index + pad) / 32;
    for (int i = 0; i < col; i++) {
        rank += (n + pad) / 32 - ((reverse5(i) ^ 1) < pad);
    }
    return rank - ((reverse5(col) ^ 1) < pad);
}
__global__ void
commonAndControl(State *s)
{
    if (s->error) {
        return;
    }
    int t = threadIdx.x;
    const auto &g = s->grant;
    __shared__ int counts[8], regs[357], conv[132];
    __shared__ unsigned long long message;
    int base = t / 2;
    bool take = t < 400 && ((t & 1) || !reserved(base, g.pci));
    int rank = rankInWave(take, counts);
    if (!t) {
        int riv = 100 * (101 - g.n) + 99 - g.start;
        unsigned dci = (2u << 26) | (riv << 13) | (g.mcs << 8) | (g.pid << 5) |
                       (g.ndi << 4) | (g.rv << 2) | 1;
        unsigned crc = 0;
        for (int i = 27; i >= 0; i--) {
            int fb = ((crc >> 15) ^ (dci >> i)) & 1;
            crc = (crc << 1) ^ (fb ? 0x1021 : 0);
        }
        message = (static_cast<unsigned long long>(dci) << 16) |
                  ((crc ^ g.rnti) & 65535);
    }
    __syncthreads();
    for (int i = 0; i < t / 64; i++) {
        rank += counts[i];
    }
    if (take) {
        regs[rank] = (t & 1) * 1200 + 6 * base;
    }
    if (t < 44) {
        // Wrap six previous bits into the tail-biting convolutional state.
        int state = ((message | (message << 44)) >> (43 - t)) & 127;
        conv[column(44, t)] = __popc(state & 0155) & 1;
        conv[44 + column(44, t)] = __popc(state & 0117) & 1;
        conv[88 + column(44, t)] = __popc(state & 0127) & 1;
    }
    __syncthreads();
    bool cfi = t >= 288;
    int j = cfi ? t - 288 : t;
    if (cfi ? j >= 16 : j >= 36 * g.aggregation) {
        return;
    }
    int sf = g.time % 10;
    int seed =
        cfi ? (sf + 1) * (2 * g.pci + 1) * 512 + g.pci : sf * 512 + g.pci;
    int reg = cfi ? 6 * ((g.pci + 50 * (j / 4)) % 200)
                  : regs[(357 + column(357, 9 * g.cce + j / 4) - g.pci) % 357];
    int bits = 0;
    for (int a = 0; a < 2; a++) {
        int i = j * 2 + a;
        int bit = cfi ? (i % 3 != g.cfi - 1) : conv[i % 132];
        bits |= (bit ^ gold(seed, i + (cfi ? 0 : 72 * g.cce))) << a;
    }
    IQ x = {bits & 1 ? -.5f : .5f, bits & 2 ? -.5f : .5f};
    IQ y = {__shfl_xor(x.re, 1), __shfl_xor(x.im, 1)};
    precoded(s, controlAt(reg, j % 4), j, x, y);
}

// Reserve pilot positions across all ports, including muted partners.
// One group per symbol preserves frequency order across the five tiles.
__global__ void
allocateData(State *s)
{
    if (s->error) {
        return;
    }
    const auto &g = s->grant;
    int l = blockIdx.x, t = threadIdx.x, total = 0;
    __shared__ int counts[4];
    for (int k = t; k < 1280; k += 256) {
        bool take = l >= g.cfi && k >= 12 * g.start &&
                    k < 12 * (g.start + g.n) &&
                    !(pilotSymbol(l) && k % 3 == g.pci % 3);
        int rank = rankInWave(take, counts);
        __syncthreads();
        for (int w = 0; w < 4; w++) {
            if (w < t / 64) {
                rank += counts[w];
            }
        }
        if (take) {
            s->loc[l][total + rank] = l * carriers + k;
        }
        total += counts[0] + counts[1] + counts[2] + counts[3];
        __syncthreads();
    }
    if (!t) {
        s->freeCount[l] = total;
    }
}
__global__ void
joinSymbols(State *s)
{
    if (s->error) {
        return;
    }
    int l = blockIdx.x, t = threadIdx.x, total = 0, start = 0;
    for (int i = 0; i < 14; i++) {
        if (i == l) {
            start = total;
        }
        total += s->freeCount[i];
    }
    if (total != dataRe) {
        if (!t && !l) {
            s->error = 2;
        }
        return;
    }
    if (!l && t <= blocks) {
        // TS 36.212 rate split uses two layers for transmit diversity.
        int pairs = total / 2;
        s->offsets[t] = 2 * (t * ((pairs + blocks - 1) / blocks) -
                             min(t, (blocks - pairs % blocks) % blocks));
    }
    for (int i = t; i < s->freeCount[l]; i += blockDim.x) {
        s->ordered[start + i] = s->loc[l][i];
    }
}
} // namespace lte
