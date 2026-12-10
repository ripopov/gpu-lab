#!/usr/bin/env bash
set -euo pipefail
root=$(dirname -- "$(realpath -- "$0")")
# Canonicalize a path that need not exist yet; the macOS realpath has no -m.
abspath() {
    local path=$1 rest= base
    [[ $path == /* ]] || path=$PWD/$path
    while [[ ! -d $path ]]; do
        rest=/${path##*/}$rest
        path=${path%/*}
        [[ -n $path ]] || path=/
    done
    base=$(cd -- "$path" && pwd -P)
    [[ -n $rest ]] && base=${base%/}
    printf '%s\n' "$base$rest"
}
usage() {
    echo "Usage: $0 [--no-build] [--vtr] [--gpu-itrace] {simdojo|gem5-kmd} sample-name [build-directory]" >&2
    exit 2
}
build_first=true
gem5_args=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        --no-build) build_first=false ;;
        --vtr|--gpu-itrace) gem5_args+=("$1") ;;
        --) shift; break ;;
        *) break ;;
    esac
    shift
done
(( $# == 2 || $# == 3 )) || usage
backend=$1
sample=$2
[[ $backend =~ ^(simdojo|gem5-kmd)$ && $sample =~ ^[a-zA-Z0-9][a-zA-Z0-9_-]*$ ]] || usage
if [[ ${#gem5_args[@]} -gt 0 && "$backend" != gem5-kmd ]]; then
    echo "${gem5_args[0]} requires the gem5-kmd backend." >&2
    exit 2
fi
build=$(abspath "${3:-$root/build}")
if $build_first; then
    if [[ "$build" != "$root/build" ]]; then
        echo 'Use --no-build with a separately built directory.' >&2
        exit 2
    fi
    "$root/build.sh" "$sample"
fi

# Bound the whole run for both CLI and CTest. The timing-model GEMM can take hours.
run_timeout=480
if [[ $backend == gem5-kmd && $sample == hip-bf16-gemm-1024x512x1024 ]]; then
    run_timeout=0
fi
TIMEFORMAT='Simulation time (wall clock): %3R seconds'
time timeout "$run_timeout" "$root/scripts/run-container.sh" "$backend" "$sample" "$build" "${gem5_args[@]}"
