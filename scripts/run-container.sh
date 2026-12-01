#!/usr/bin/env bash
set -euo pipefail

backend=$1
sample=$2
build=$3
shift 3
app="$build/bin/$sample"
[[ -x "$app" ]] || { echo "Build $app before testing." >&2; exit 1; }

source "$(dirname -- "$0")/images.sh"
if [[ -f "$app.sdk-image" ]]; then
    SDK_IMAGE=$(<"$app.sdk-image")
elif [[ -f "$build/sdk-image.txt" ]]; then
    # Older build trees recorded the SDK only once, at configure time.
    SDK_IMAGE=$(<"$build/sdk-image.txt")
fi
resolve_sdk
if [[ $backend == gem5-kmd ]]; then
    resolve_runner
fi

results="$build/results/$backend/$sample"
mkdir -p "$results"
output=$(mktemp -d "$results/run-XXXXXXXX")
mkdir "$output/runtime"
rm -f "$results/latest"
ln -s "${output##*/}" "$results/latest"
echo "Run output: $output"

client="gpu-lab-${output##*/}"
server="$client-gem5"
cleanup() {
    docker rm -f "$client" >/dev/null 2>&1 || true
    if [[ $backend == gem5-kmd ]]; then
        docker logs "$server" > "$output/gem5.log" 2>&1 || true
        docker rm -f "$server" >/dev/null 2>&1 || true
    fi
    rm -rf "$output/runtime"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

uid=$(id -u)
gid=$(id -g)
docker_run=(docker run --init --pull never --network none --platform "$platform"
    -v "$output/runtime:/run/rocjitsu")

start_gem5() {
    local args_env=()
    if (( $# )); then
        # The runner reads NUL-delimited gem5 options from the shared mount.
        printf '%s\0' "$@" > "$output/runtime/gem5-args.bin"
        args_env=(-e HSAKMT_GEM5_ARGS_FILE=/run/rocjitsu/gem5-args.bin)
    fi
    "${docker_run[@]}" --detach --name "$server" --shm-size 2g \
        -e HSAKMT_RUN_UID="$uid" -e HSAKMT_RUN_GID="$gid" -e HSAKMT_OUTPUT_DIR=/outputs \
        "${args_env[@]}" -v "$output:/outputs" "$runner" run >/dev/null

    local attempt
    for ((attempt = 0; attempt < 60; ++attempt)); do
        [[ -S "$output/runtime/daemon.sock" ]] && return 0
        [[ $(docker inspect --format '{{.State.Running}}' "$server") == true ]] || break
        sleep 1
    done
    echo "gem5 did not become ready. See $output/gem5.log" >&2
    return 1
}

run_sample() {
    local launcher=(rocjitsu-run)
    if [[ $backend == simdojo ]]; then
        # TODO: Drop this wrapper after rebuilding the SDK image with Rocjitsu's
        # getppid() == 1 warning trigger removed.
        # Rocjitsu warns when its parent is PID 1, even if that parent reaps
        # keepers. Keep a shell parent and let Docker's init signal the group.
        docker_run+=(-e TINI_KILL_PROCESS_GROUP=1)
        launcher=(/bin/sh -c 'trap ":" INT TERM; "$@"; exit "$?"' sh rocjitsu-run)
    fi
    "${docker_run[@]}" --rm --name "$client" --user "$uid:$gid" \
        -e HOME=/tmp -e ROCJITSU_RUNTIME_DIR=/run/rocjitsu \
        -v "$build/bin:/apps:ro" -v "$output:/tmp" -w /tmp \
        -v "$(dirname -- "$0")/dump-gpu-asm.sh:/dump-gpu-asm.sh:ro" \
        "$sdk" bash -c '
            if bash /dump-gpu-asm.sh "$1" > gpu.asm.tmp 2> gpu-asm.log; then
                mv gpu.asm.tmp gpu.asm
                rm gpu-asm.log
            else
                rm -f gpu.asm.tmp
                echo "GPU disassembly failed. See gpu-asm.log." >&2
            fi
            shift
            exec "$@"
        ' bash "/apps/$sample" "${launcher[@]}" "$@" "/apps/$sample" \
        2>&1 | tee "$output/app.log"
}

if [[ $backend == simdojo ]]; then
    run_sample
else
    start_gem5 "$@"
    # Socket peer credentials and process_vm_* require mutually visible PIDs.
    docker_run+=(--pid="container:$server")
    run_sample --attach
    status=$(timeout 60 docker wait "$server")
    [[ $status == 0 ]] || { echo "gem5 exited with status $status." >&2; exit 1; }
fi
