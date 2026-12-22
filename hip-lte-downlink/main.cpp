#include <hip/hip_runtime.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>

#include "channels.hh"
#include "image.hh"
#include "verify.hh"
#include "wire.hh"

namespace
{

using namespace lte;

void
checkHip(hipError_t result, const char *call)
{
    if (result != hipSuccess) {
        throw std::runtime_error(std::string(call) + ": " +
                                 hipGetErrorString(result));
    }
}

#define HIP(call) checkHip((call), #call)
void
cleanup(hipError_t r)
{
    if (r != hipSuccess) {
        fprintf(stderr, "HIP cleanup: %s\n", hipGetErrorString(r));
        std::abort();
    }
}

template <class T> class Buffer
{
  public:
    explicit Buffer(size_t count, bool pinned = false)
        : count(count), pinned(pinned)
    {
        if (pinned) {
            HIP(hipHostMalloc(&ptr, bytes()));
        } else {
            HIP(hipMalloc(&ptr, bytes()));
        }
    }

    Buffer(const Buffer &) = delete;
    Buffer &operator=(const Buffer &) = delete;

    ~Buffer()
    {
        if (pinned) {
            cleanup(hipHostFree(ptr));
        } else {
            cleanup(hipFree(ptr));
        }
    }

    size_t
    bytes() const
    {
        return sizeof(T) * count;
    }
    T *
    data() const
    {
        return ptr;
    }

  private:
    T *ptr = nullptr;
    size_t count;
    bool pinned;
};

struct Stream
{
    hipStream_t stream = nullptr;
    Stream() { HIP(hipStreamCreateWithFlags(&stream, hipStreamNonBlocking)); }
    ~Stream() { cleanup(hipStreamDestroy(stream)); }
};

struct Graph
{
    hipGraph_t graph = nullptr;
    hipGraphExec_t exec = nullptr;
    ~Graph()
    {
        if (exec != nullptr) {
            cleanup(hipGraphExecDestroy(exec));
        }
        if (graph != nullptr) {
            cleanup(hipGraphDestroy(graph));
        }
    }
};

struct Event
{
    hipEvent_t event;
    Event() { HIP(hipEventCreateWithFlags(&event, hipEventDisableTiming)); }
    ~Event() { cleanup(hipEventDestroy(event)); }
};
using Clock = std::chrono::steady_clock;
double
elapsed(Clock::time_point t)
{
    return std::chrono::duration<double, std::micro>(Clock::now() - t).count();
}

void
run(const Reference &ref, int tolerance, int trials, std::string mode,
    int threads, bool tiled, bool branch, bool parallel)
{
    bool debug = mode == "debug", timed = mode == "timed";
    require(debug || timed || mode == "trace", "invalid mode");
    hipDeviceProp_t props{};
    HIP(hipGetDeviceProperties(&props, 0));
    printf("DEVICE %s %d %d\n", props.gcnArchName, props.warpSize,
           props.multiProcessorCount);
    require(std::string(props.gcnArchName).find("gfx942") == 0 &&
                props.warpSize == 64 &&
                (debug || props.multiProcessorCount == 8),
            "expected gfx942 wave64");
    Buffer<Byte> input(inputBytes, true), frames(wireBytes, true),
        rgb(rgbBytes, true);
    Buffer<Byte> d(inputBytes), wire(wireBytes), pixels(rgbBytes);
    Buffer<State> state(1);
    Buffer<uint64_t> stamps(7);
    Stream queue, copy;
    Event ready, done;
    auto stream = queue.stream;
    State *s = state.data();
    memcpy(input.data(), ref.raw.data(), inputBytes);
    auto capture = [&](Graph &graph, bool fault) {
        HIP(hipStreamBeginCapture(stream, hipStreamCaptureModeGlobal));
        auto mark = [&](int i, hipStream_t q) {
            if (timed) {
                gpuTimestamp<<<1, 1, 0, q>>>(stamps.data() + i);
                HIP(hipGetLastError());
            }
        };
        mark(0, stream);
        HIP(hipMemcpyAsync(d.data(), input.data(), inputBytes,
                           hipMemcpyHostToDevice, stream));
        mark(1, stream);
        decodeTti<<<1, 1, 0, stream>>>(d.data(), s);
        HIP(hipGetLastError());
        clearGrid<<<263, 256, 0, stream>>>(s);
        HIP(hipGetLastError());
        pilots<<<14, 256, 0, stream>>>(s);
        HIP(hipGetLastError());
        commonAndControl<<<1, 512, 0, stream>>>(s);
        HIP(hipGetLastError());
        allocateData<<<14, 256, 0, stream>>>(s);
        HIP(hipGetLastError());
        joinSymbols<<<14, 256, 0, stream>>>(s);
        HIP(hipGetLastError());
        transportCrc<<<tiles, 128, 0, stream>>>(d.data(), s);
        HIP(hipGetLastError());
        turboEncode<<<blocks, 768, 0, stream>>>(d.data(), s);
        HIP(hipGetLastError());
        rateIndex<<<32, 256, 0, stream>>>(s);
        HIP(hipGetLastError());
        mapData<<<dataRe / threads, threads, 0, stream>>>(s);
        HIP(hipGetLastError());
        packFronthaul<<<228, 320, 0, stream>>>(s, wire.data(), parallel);
        HIP(hipGetLastError());
        if (fault) {
            inject<<<1, 1, 0, stream>>>(wire.data());
            HIP(hipGetLastError());
        }
        mark(2, stream);
        auto download = [&](hipStream_t q) {
            HIP(hipMemcpyAsync(frames.data(), wire.data(), wireBytes,
                               hipMemcpyDeviceToHost, q));
            mark(4, q);
        };
        if (branch) {
            HIP(hipEventRecord(ready.event, stream));
            HIP(hipStreamWaitEvent(copy.stream, ready.event, 0));
            download(copy.stream);
            HIP(hipEventRecord(done.event, copy.stream));
        }
        if (tiled) {
            fronthaulToRgb<true>
                <<<38 * 7, 256, 0, stream>>>(wire.data(), pixels.data());
        } else {
            fronthaulToRgb<false>
                <<<263, 256, 0, stream>>>(wire.data(), pixels.data());
        }
        HIP(hipGetLastError());
        mark(3, stream);
        if (!branch) {
            download(stream);
        }
        HIP(hipMemcpyAsync(rgb.data(), pixels.data(), rgbBytes,
                           hipMemcpyDeviceToHost, stream));
        if (branch) {
            HIP(hipStreamWaitEvent(stream, done.event, 0));
        }
        mark(5, stream);
        mark(6, stream);
        HIP(hipStreamEndCapture(stream, &graph.graph));
        size_t nodes = 0;
        HIP(hipGraphGetNodes(graph.graph, nullptr, &nodes));
        printf("GRAPH %zu\n", nodes);
        HIP(hipGraphInstantiate(&graph.exec, graph.graph, nullptr, nullptr,
                                0));
    };
    Graph graph;
    capture(graph, false);
    auto replay = [&](const Graph &g) {
        HIP(hipGraphLaunch(g.exec, stream));
        HIP(hipStreamSynchronize(stream));
    };
    for (int i = 0; i < trials; i++) {
        if (debug) {
            HIP(hipMemset(wire.data(), 0xa5, wireBytes));
            HIP(hipMemset(pixels.data(), 0xa5, rgbBytes));
        }
        replay(graph);
        if (timed) {
            uint64_t ticks[7];
            HIP(hipMemcpy(ticks, stamps.data(), sizeof ticks,
                          hipMemcpyDeviceToHost));
            printf("CYCLES");
            for (auto v : ticks) {
                printf(" %llu", (unsigned long long)v);
            }
            puts("");
        }
        save("fronthaul.bin", frames.data(), wireBytes);
        save("grid.rgb", rgb.data(), rgbBytes);
        auto start = Clock::now();
        auto grid = verify(ref, frames.data(), rgb.data(), tolerance);
        if (debug) {
            std::vector<IQ> actual(samples);
            HIP(hipMemcpy(actual.data(), s->grid, samples * sizeof(IQ),
                          hipMemcpyDeviceToHost));
            for (int j = 0; j < samples; j++) {
                auto a = actual[j], b = ref.floats[j];
                require(fabs(a.re - b.re) <= 2e-7 && fabs(a.im - b.im) <= 2e-7,
                        "float grid mismatch " + std::to_string(j));
            }
        }
        double us = elapsed(start);
        start = Clock::now();
        render(grid, rgb.data());
        printf("HOST_US %.3f %.3f\n", us, elapsed(start));
    }
    if (debug) {
        Graph mutated;
        capture(mutated, true);
        replay(mutated);
        auto altered = decode(frames.data(), wireBytes);
        require(altered[0] != ref.grid[0] &&
                    memcmp(rgb.data() + pixelIndex(0),
                           ref.rgb.data() + pixelIndex(0), 3),
                "fault did not affect IQ and RGB");
        auto [a, b] = altered[0];
        auto expected = palette(a / 16384., b / 16384.);
        for (int j = 0; j < 3; j++) {
            require(abs(expected[j] - rgb.data()[pixelIndex(0) + j]) <= 1,
                    "fault color");
        }
        bool rejected = false;
        puts("INJECTION");
        try {
            verify(ref, frames.data(), rgb.data(), 0);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        require(rejected, "missed IQ injection");
    }
}
} // namespace
int
main(int argc, char **argv)
{
    try {
        if (argc == 1) {
            auto data = std::filesystem::canonical("/proc/self/exe").parent_path() / "lte-data";
            run(Reference(data.string()), 0, 1, "debug", 128, true, false, true);
            puts("HIGH-PHY PASS");
            return 0;
        }
        require(argc == 9, "usage: hip-lte-downlink DIR IQ_LSB TRIALS "
                           "debug|timed|trace THREADS TILED BRANCH PARALLEL");
        int tol = std::stoi(argv[2]), n = std::stoi(argv[3]),
            threads = std::stoi(argv[5]);
        require(tol >= 0 && tol <= 65535 && n > 0 && n <= 1000 &&
                    (threads == 128 || threads == 256),
                "invalid parameters");
        run(Reference(argv[1]), tol, n, argv[4], threads, std::stoi(argv[6]),
            std::stoi(argv[7]), std::stoi(argv[8]));
        puts("HIGH-PHY PASS");
    } catch (const std::exception &e) {
        fprintf(stderr, "hip-lte-downlink: %s\n", e.what());
        return 1;
    }
}
