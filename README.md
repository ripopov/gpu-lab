# GPU lab samples

Self-checking HIP examples targeting gfx942 (MI300X):

- **hip-vector-add** adds two vectors.
- **hip-memcopy** copies an integer buffer with a GPU kernel.
- **[hip-julia-fractal](hip-julia-fractal/README.md)** renders a supersampled
  320×240 Julia fractal.
- **hip-bf16-gemm-1024x512x1024** computes a BF16 GEMM with a scalar FP32 accumulator per output.

All validate their GPU results and return a nonzero status on failure.
The vector-add and memory-copy sizes exercise multiple blocks and a partially
filled final block.

## Project layout

Each sample has its own directory at the project root:

```text
hip-vector-add/
  main.cpp
hip-memcopy/
  main.cpp
hip-julia-fractal/
  main.cpp
  README.md
common/
  hip-check.hpp
```

To add a sample, create a root directory containing its `.cpp` or `.hip` sources
and add one line to the root `CMakeLists.txt`:

```cmake
add_hip_sample(my-sample)
```

The shared setup lives in `cmake/HipSamples.cmake`; the root CMake file only
declares the project and lists samples.

`add_hip_sample()` collects sources and `.h`/`.hpp` headers directly in that directory,
applies the shared HIP compiler settings and includes `common/`, and registers
both simulator tests. Source additions and removals trigger CMake reconfiguration
on the next build. No per-sample CMake file is needed. Use letters, digits, `_`
and `-` in sample names, starting with a letter or digit.

Build targets and run commands use the directory name:

```sh
./build.sh my-sample
./run.sh simdojo my-sample
./run.sh gem5-kmd my-sample
```

`./test.sh` automatically includes the new sample.

## Requirements

Use an AMD64 or ARM64 Linux host with Docker access, Bash, and GNU coreutils.
Running `./test.sh` also requires CMake 3.25+ on the host.

```sh
export SDK_IMAGE=ghcr.io/ripopov/gem5-gpu-hsakmt-sdk:latest
export RUNNER_IMAGE=ghcr.io/ripopov/gem5-gpu-hsakmt-runner:latest
docker pull "$SDK_IMAGE"
docker pull "$RUNNER_IMAGE"

./run.sh simdojo hip-vector-add
./run.sh gem5-kmd hip-vector-add
```
