# LTE downlink in one HIP graph

The GPU reads one [MAC dump](fixtures/macdump-v1.md), encodes a 1 ms LTE
subframe, builds a four-port frequency grid and packs 228 Ethernet frames.
It then reads the IQ16 samples back from the packets to color the grid.
The example covers frame 0, subframe 2, PCI 42, 100 PRBs, 64-QAM and
four-port transmit diversity. Processing ends before the inverse FFT.

## Run from the repository root

```sh
./run.sh simdojo hip-lte-downlink
./run.sh gem5-kmd hip-lte-downlink
```

Find the files under `build/results/<backend>/hip-lte-downlink/latest/`.

## Run this directory on its own

Use Linux, Docker and an installed SDK image with HIP for gfx942, CMake
3.25+, Ninja, Python 3 and Rocjitsu. From this directory, choose a writable
output directory and run the following commands.

```sh
out=$(mktemp -d)
echo "$out"
docker run --rm --init --pull never --network none \
    --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$PWD:/src:ro" -v "$out:/work" -w /work \
    "${SDK_IMAGE:-gem5-gpu-hsakmt-sdk:local}" bash -ec '
        cmake -S /src -B build -G Ninja
        cmake --build build
        rocjitsu-run build/bin/hip-lte-downlink
    '
```

The build verifies the bundled checksums, extracts the references into
`bin/lte-data` beside the executable and runs the host tests. Keep that
directory with the executable if you move it.

## Check the results

The host checks the floating-point grid, [fronthaul frames](fixtures/fronthaul.md)
and RGB values. The default requires exact IQ16 values. The host tests
deliberately use malformed inputs. A second GPU graph changes one IQ sample
to check that the color changes and the verifier rejects the corruption.
Expect a mismatch after `INJECTION` followed by `HIGH-PHY PASS`.

The clean run writes three files in the working directory.

* `grid.bmp` shows ports P0–P3 from left to right, with 14 symbols per port.
  Frequency increases upward. Phase sets hue and magnitude sets brightness.
* `grid.rgb` contains 56 × 1,200 top-down RGB888 pixels.
* `fronthaul.bin` contains the frames in wire order.

For experiments, the executable also accepts explicit arguments.
The default run is equivalent to the following command inside the SDK
container from the standalone example.

```sh
rocjitsu-run build/bin/hip-lte-downlink build/bin/lte-data 0 1 debug 128 1 0 1
```

After the data directory, specify IQ tolerance in integer steps, replay count,
mode, mapping threads (128 or 256), tiled RGB conversion, branched download
and parallel header stores. The last three switches use 0 or 1. Keep branched
download off on gem5-kmd because it can trigger GPU page faults. The optional
`timed` and `trace` modes require an eight-CU device and skip fault injection.
Only `timed` adds GPU timestamp kernels.
