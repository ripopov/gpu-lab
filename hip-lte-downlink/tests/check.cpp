#define __host__
#define __device__
#include "../verify.hh"

using namespace lte;
template <class F>
void
reject(F f)
{
    try {
        f();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("invalid input accepted");
}
int
main(int argc, char **argv)
{
    require(argc == 2, "pass a staged fixture");
    Reference ref(argv[1]);
    verify(ref, ref.wire.data(), ref.rgb.data(), 0);
    // A one-step I error is allowed only with an explicit tolerance.
    auto perturbed = ref.wire;
    ++perturbed[271];
    reject([&] { verify(ref, perturbed.data(), ref.rgb.data(), 0); });
    verify(ref, perturbed.data(), ref.rgb.data(), 1);
    // Muted samples must stay at zero even with a nonzero tolerance.
    perturbed = ref.wire;
    perturbed[275] = 1;
    reject([&] { verify(ref, perturbed.data(), ref.rgb.data(), 1); });
    auto bad = ref.raw;
    bad[130] ^= 1;
    reject([&] { checkInput(bad); });
    bad = ref.raw;
    bad.pop_back();
    reject([&] { checkInput(bad); });
    bad = ref.raw;
    bad.insert(bad.end(), ref.raw.begin() + 26, ref.raw.end());
    reject([&] { checkInput(bad); });
    bad = ref.raw;
    bad[18] = 2;
    reject([&] { checkInput(bad); });
    for (int i : {0, 19, 44, 240 + 20, 240 + 28}) {
        bad = ref.wire;
        bad[i] ^= 1;
        reject([&] { decode(bad.data(), bad.size()); });
    }
    bad = ref.wire;
    std::swap_ranges(bad.begin(), bad.begin() + 60, bad.begin() + 60);
    reject([&] { decode(bad.data(), bad.size()); });
    require(quantize(.5f / 16384) == 1 && quantize(-.5f / 16384) == -1 &&
                quantize(3) == 32767 && quantize(-3) == -32768,
            "ties/saturation");
    auto small = segment(6143), exact = segment(6144), big = segment(6145);
    require(small.count == 1 && small.filler == 1 && exact.count == 1 &&
                exact.filler == 0 && big.count == 2 &&
                big.lower * big.small + (2 - big.lower) * big.large -
                        big.filler ==
                    6193,
            "segmentation boundary");
    puts("Host tests passed");
}
