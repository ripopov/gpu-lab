#pragma once
#include "profile.hh"

namespace lte
{
struct State
{
    Grant grant;
    int error;
    int freeCount[14], offsets[7];
    uint16_t loc[14][1200];
    uint16_t ordered[dataRe];
    uint32_t partials[tiles], encoded[blocks][769];
    uint16_t rate[3 * (codeBlockMax + 4)];
    IQ grid[samples];
};

__global__ void
decodeTti(const uint8_t *d, State *s)
{
    s->error = !parse(d, s->grant);
}

constexpr uint32_t crc24A = 0x864cfb;
__host__ __device__ constexpr uint32_t
advanceCrc(uint32_t r, uint32_t p)
{
    return ((r << 1) & 0xffffff) ^ ((r >> 23) ? p : 0);
}
template <int N> struct Weights
{
    uint32_t w[N]{};
    constexpr Weights(uint32_t p, int stride)
    {
        uint32_t r = p;
        for (int i = N - 1; i >= 0; --i) {
            w[i] = r;
            for (int j = 0; j < stride; j++) {
                r = advanceCrc(r, p);
            }
        }
    }
};
__device__ __constant__ Weights<payloadBytes> crcA(crc24A, 8);
__device__ __constant__ Weights<6120> crcB(0x800063, 1);

// Wave reductions and the paired RSC prefix scan adapted from the lab's
// hip-lte-downlink-graph. All schedule-specific inputs come from decodeTti.
constexpr int waveSize = 64;
static_assert(turboMaxThreads % waveSize == 0);

__global__ void
gpuTimestamp(uint64_t *target)
{
    uint64_t cycles;
    asm volatile("s_memtime %0\n\ts_waitcnt lgkmcnt(0)"
                 : "=s"(cycles)::"memory");
    *target = cycles;
}

__device__ inline uint32_t
waveXor(uint32_t value)
{
    for (int exchange = waveSize / 2; exchange > 0; exchange /= 2) {
        value ^= __shfl_xor(value, exchange, waveSize);
    }
    return value;
}

__device__ inline uint32_t
blockXor(uint32_t value, uint32_t *waveValues)
{
    const int thread = threadIdx.x;
    value = waveXor(value);
    if (thread % waveSize == 0) {
        waveValues[thread / waveSize] = value;
    }
    __syncthreads();
    uint32_t result = 0;
    for (int wave = 0; wave < int(blockDim.x) / waveSize; ++wave) {
        result ^= waveValues[wave];
    }
    return result;
}

__global__ void
transportCrc(const uint8_t *d, State *s)
{
    if (s->error) {
        return;
    }
    __shared__ uint32_t waveValues[2];
    int byte = blockIdx.x * crcTileBytes + threadIdx.x;
    uint32_t r = 0;
    if (byte < s->grant.bytes) {
        uint8_t v = d[s->grant.offset + byte];
        uint32_t w = crcA.w[byte];
        for (int j = 7; j >= 0; --j) {
            r = advanceCrc(r, crc24A) ^ (((v >> j) & 1) ? w : 0);
        }
    }
    uint32_t result = blockXor(r, waveValues);
    if (!threadIdx.x) {
        s->partials[blockIdx.x] = result;
    }
}
// RSC states keep the newest register in bit zero. The zero-input state
// transition is a linear map with period seven, per TS 36.212 §5.1.3.2.
__host__ __device__ constexpr unsigned
nextRsc(unsigned state, unsigned input)
{
    return ((state << 1) & 6) | (((state >> 2) ^ (state >> 1) ^ input) & 1);
}

constexpr uint32_t
makeRscPower(int power)
{
    uint32_t packed = 0;
    for (unsigned state = 0; state < 8; ++state) {
        unsigned result = state;
        for (int j = 0; j < power; ++j) {
            result = nextRsc(result, 0);
        }
        packed |= result << (4 * state);
    }
    return packed;
}

__device__ __constant__ uint32_t rscPowers[7] = {
    makeRscPower(0), makeRscPower(1), makeRscPower(2), makeRscPower(3),
    makeRscPower(4), makeRscPower(5), makeRscPower(6)};

__device__ inline unsigned
rotateRsc(unsigned pair, int power)
{
    const uint32_t packed = rscPowers[power];
    const unsigned low = (packed >> ((pair & 7) * 4)) & 7;
    const unsigned high = (packed >> ((pair >> 4) * 4)) & 7;
    return low | (high << 4);
}

__device__ inline uint32_t
exclusivePrefixXor(uint32_t value, uint32_t *waveValues)
{
    const int thread = threadIdx.x;
    const int lane = thread % waveSize;
    const int wave = thread / waveSize;
    uint32_t inclusive = value;
    for (int offset = 1; offset < waveSize; offset *= 2) {
        const auto lower = __shfl_up(inclusive, offset, waveSize);
        if (lane >= offset) {
            inclusive ^= lower;
        }
    }
    if (lane == waveSize - 1) {
        waveValues[wave] = inclusive;
    }
    __syncthreads();
    uint32_t result = inclusive ^ value;
    for (int i = 0; i < wave; ++i) {
        result ^= waveValues[i];
    }
    return result;
}

__device__ inline unsigned
rscParity(unsigned oldState, unsigned next)
{
    return ((oldState >> 2) ^ oldState ^ next) & 1;
}

__global__
__launch_bounds__(turboMaxThreads) void turboEncode(const uint8_t *d, State *s)
{
    if (s->error || int(blockIdx.x) >= s->grant.count) {
        return;
    }
    __shared__ uint8_t payload[codeBlockMax];
    __shared__ uint32_t waveValues[turboMaxThreads / waveSize], crc;
    int thread = threadIdx.x;
    auto *encoded = s->encoded[blockIdx.x];
    auto *tb = d + s->grant.offset;
    int tbBits = 8 * s->grant.bytes;
    constexpr int dataBits = codeBlockMax - 24;
    if (thread < waveSize) {
        auto result = waveXor(thread < tiles ? s->partials[thread] : 0);
        if (!thread) {
            crc = result;
        }
    }
    __syncthreads();
    uint32_t contribution = 0;
    for (int i = thread; i < dataBits; i += turboMaxThreads) {
        int index = blockIdx.x * dataBits + i;
        unsigned bit = index < tbBits ? (tb[index / 8] >> (7 - index % 8)) & 1
                                      : (crc >> (23 - (index - tbBits))) & 1;
        payload[i] = bit;
        if (bit) {
            contribution ^= crcB.w[i];
        }
    }
    auto cbCrc = blockXor(contribution, waveValues);
    if (thread < 24) {
        payload[dataBits + thread] = (cbCrc >> (23 - thread)) & 1;
    }
    __syncthreads();
    // Each active lane owns eight consecutive trellis steps. Keep both
    // input sequences in registers across the block-wide prefix scan.
    const int start = thread * turboChunkBits;
    unsigned natural = 0;
    unsigned interleaved = 0;
    unsigned first = 0;
    unsigned second = 0;
    if (start < codeBlockMax) {
        for (int i = 0; i < turboChunkBits; ++i) {
            const unsigned a = payload[start + i];
            const unsigned j = start + i;
            const unsigned b =
                payload[(j * (interleaver.f1 +
                              (j * interleaver.f2) % codeBlockMax)) %
                        codeBlockMax];
            natural |= a << i;
            interleaved |= b << i;
            first = nextRsc(first, a);
            second = nextRsc(second, b);
        }
    }
    // Express the chunk's contribution in the starting coordinate system.
    const auto normalized = rotateRsc(first | (second << 4),
                                      (7 - (start + turboChunkBits) % 7) % 7);
    const auto prefix = exclusivePrefixXor(normalized, waveValues);
    if (start >= codeBlockMax) {
        return;
    }
    const auto state = rotateRsc(prefix, start % 7);
    first = state & 7;
    second = state >> 4;
    uint32_t packed = 0;
    for (int i = 0; i < turboChunkBits; ++i) {
        const unsigned bit = (natural >> i) & 1;
        const auto nextFirst = nextRsc(first, bit);
        const auto nextSecond = nextRsc(second, (interleaved >> i) & 1);
        const unsigned triple = bit | (rscParity(first, nextFirst) << 1) |
                                (rscParity(second, nextSecond) << 2);
        packed |= triple << (3 * i);
        first = nextFirst;
        second = nextSecond;
    }
    encoded[thread] = packed;
    if (start + turboChunkBits == codeBlockMax) {
        uint32_t tail = 0;
        int shift = 0;
        for (unsigned state : {first, second}) {
            for (int i = 0; i < 3; ++i) {
                const auto bit = ((state >> 2) ^ (state >> 1)) & 1;
                const auto next = nextRsc(state, bit);
                tail |= (bit | (rscParity(state, next) << 1)) << shift;
                shift += 2;
                state = next;
            }
        }
        encoded[thread + 1] = tail;
    }
}

// A Gold bit is the parity of the initial x2 state against a linear
// feedback mask. Bit 31 carries the x1 term. Skip Nc once at compile time.
struct Gold
{
    uint32_t masks[capacity]{};
    constexpr Gold()
    {
        uint32_t a = 1, b = 1;
        for (int i = -1600; i < capacity; i++) {
            if (i >= 0) {
                masks[i] = b | (a << 31);
            }
            a = (a >> 1) | (((a ^ (a >> 3)) & 1) << 30);
            b = ((b << 1) & 0x7fffffff) ^ ((b >> 30) ? 15 : 0);
        }
    }
};
__device__ __constant__ Gold sequence{};
__device__ inline unsigned
gold(unsigned seed, int i)
{
    return __popc(sequence.masks[i] & (seed | 0x80000000u)) & 1;
}
__device__ inline int
reverse5(int i)
{
    return __brev(i) >> 27;
}

// Each column has 193 rows. Skip the 28 leading NULLs in each
// sub-block interleaver, including the wrap of parity stream 2.
// All six blocks have the same K, so they share one compact map.
__global__ void
rateIndex(State *s)
{
    if (s->error) {
        return;
    }
    int col = blockIdx.x, row = threadIdx.x;
    if (row >= 193) {
        return;
    }
    int k = reverse5(col), pos = 32 * row + k;
    int extras = 0, parityExtras = 0;
    for (int j = 0; j < col; j++) {
        int v = reverse5(j);
        extras += v >= 28;
        parityExtras += (v >= 28) + (v >= 27) - (v == 31);
    }
    int sys = 192 * col + extras + row - (k < 28);
    int par = 6148 + 384 * col + parityExtras + 2 * row - (k < 28) - (k < 27);
    if (pos >= 28) {
        s->rate[sys] = 3 * (pos - 28);
        s->rate[par] = 3 * (pos - 28) + 1;
    }
    if (pos >= 27 && pos < 6175) {
        s->rate[par + 1] = 3 * (pos - 27) + 2;
    }
}

__device__ inline void
precoded(State *s, int at, int j, IQ x, IQ mate)
{
    int p = (j >> 1) & 1;
    s->grid[p * plane + at] = x;
    // Use a real multiply for the alternating conjugate sign. The lab
    // model ignores source negation on v_cndmask_b32.
    float sign = float(2 * (j & 1) - 1);
    s->grid[(p + 2) * plane + at] = {sign * mate.re, -sign * mate.im};
}
__device__ inline float
axis(int bits, int qm)
{
    int amp = 1;
    for (int i = qm - 2; i > 0; i -= 2) {
        amp = (1 << (qm - i) / 2) - (1 - 2 * ((bits >> i) & 1)) * amp;
    }
    return (1 - 2 * (bits & 1)) * amp *
           (qm == 6   ? 0.15430334996f
            : qm == 4 ? 0.316227766f
                      : 0.707106781f);
}
__global__ void
mapData(State *s)
{
    if (s->error) {
        return;
    }
    int j = blockIdx.x * blockDim.x + threadIdx.x;
    if (j >= dataRe) {
        return;
    }
    auto &g = s->grant;
    int b = 0;
    for (int i = 1; i < blocks; i++) {
        if (j >= s->offsets[i]) {
            b = i;
        }
    }
    // RV0 begins at column 2, after two columns of 192 valid bits.
    // Other RV boundaries are derived by counting the extra first rows.
    int col = 2 + 24 * g.rv;
    int start = 192 * min(32, col) + 384 * max(0, (col - 32) / 2);
    for (int i = 0; i < min(32, col); i++) {
        start += reverse5(i) >= 28;
    }
    for (int i = 0; i < (col - 32) / 2; i++) {
        int k = reverse5(i);
        start += (k >= 28) + (k >= 27) - (k == 31);
    }
    unsigned seed = (g.rnti << 14) + 512 * (g.time % 10) + g.pci;
    int bits = 0;
    for (int i = 0; i < g.qm; i++) {
        int idx = (start + (j - s->offsets[b]) * g.qm + i) % 18444;
        int bit = s->rate[idx];
        int v = (s->encoded[b][bit / 24] >> (bit % 24)) & 1;
        bits |= (v ^ gold(seed, j * g.qm + i)) << i;
    }
    IQ x = {axis(bits, g.qm), axis(bits >> 1, g.qm)};
    IQ y = {__shfl_xor(x.re, 1), __shfl_xor(x.im, 1)};
    precoded(s, s->ordered[j], j, x, y);
}
} // namespace lte
