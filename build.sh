#!/usr/bin/env bash
set -euo pipefail
root=$(dirname -- "$(realpath -- "$0")")
# Bare arguments are sample names; leading options pass through to cmake --build.
if [[ $# -gt 0 && $1 != -* ]]; then
    set -- --target "$@"
fi
source "$root/scripts/images.sh"
resolve_sdk
mkdir -p "$root/build"
exec docker run --rm --pull never --network none --platform "$platform" \
    --user "$(id -u):$(id -g)" -e HOME=/tmp \
    -v "$root:$root:ro" -v "$root/build:$root/build" -w "$root" \
    -e SDK_IMAGE="$sdk" "$sdk" bash -ec '
        cmake --preset default -DSDK_IMAGE="$SDK_IMAGE"
        cmake --build --preset default --parallel "$@"
    ' bash "$@"
