# GPU lab samples

Self-checking HIP examples targeting `gfx942` (AMD CDNA 3):

- **hip-vector-add** adds two vectors.
- **hip-memcopy** copies an integer buffer with a GPU kernel.
- **hip-lds** stages 128 integers per block in LDS and sums them in thread 0 after a block-wide barrier.
- **[hip-julia-fractal](hip-julia-fractal/README.md)** renders a supersampled
  320×240 Julia fractal.
- **hip-bf16-gemm-1024x512x1024** computes a BF16 GEMM with a scalar FP32 accumulator per output.
- **[hip-lte-downlink](hip-lte-downlink/README.md)** encodes an LTE subframe and checks the fronthaul packets and four-port resource grid.

All validate their GPU results and return a nonzero status on failure.
The vector-add and memory-copy sizes exercise multiple blocks and a partially
filled final block.

## Adding a sample

Create a directory at the project root for your `.cpp` or `.hip` sources. Register it in the root `CMakeLists.txt` using its directory name:

```cmake
add_hip_sample(my-sample)
```

This applies the shared HIP build settings and adds the sample to `./test.sh` for both simulators. To run it individually, use `./run.sh simdojo my-sample` or `./run.sh gem5-kmd my-sample`.

## How gem5-kmd works

The `gem5-kmd` backend uses two Docker images:

- **SDK image (`SDK_IMAGE`)** builds the HIP sample and runs it as a native
  Linux process.
- **Runner image (`RUNNER_IMAGE`)** runs gem5, which simulates the MI300X GPU
  and provides the GPU driver interface through Rocjitsu.

The launcher mounts the same directory into both containers so the sample can
reach gem5 through a Unix socket. When the sample submits GPU work, gem5 runs it
on the simulated GPU. The sample waits for completion and checks the results.

## Building and running

Use an AMD64 or ARM64 Linux host with Docker access, Bash, and GNU coreutils.
Running `./test.sh` also requires CMake 3.25+ on the host.

```sh
export SDK_IMAGE=ghcr.io/ripopov/gem5-gpu-hsakmt-sdk:latest
export RUNNER_IMAGE=ghcr.io/ripopov/gem5-gpu-hsakmt-runner:latest
docker pull "$SDK_IMAGE"
docker pull "$RUNNER_IMAGE"

./run.sh simdojo hip-vector-add
./run.sh gem5-kmd hip-vector-add
./test.sh simdojo  # fast functional suite
```

Find the latest output in `build/results/<backend>/<sample>/latest/`.

With `gem5-kmd`, use `--gpu-itrace` to write per-wave GPU instruction traces
under `instruction-trace/`. Use `--vtr` to write `trace.vtr`. You can enable both
in the same run:

```sh
./run.sh --vtr --gpu-itrace gem5-kmd hip-vector-add
```

Both backends save the disassembly of the sample executable's embedded AMDGPU
code objects as `gpu.asm` in that run directory, including with `--no-build`.
If disassembly fails, the simulator still runs and diagnostics go to
`gpu-asm.log`.
