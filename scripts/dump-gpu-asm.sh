#!/usr/bin/env bash
set -euo pipefail

app=$1
if ! objdump=$(command -v llvm-objdump-22 || command -v llvm-objdump); then
    echo "llvm-objdump is missing from the SDK image." >&2
    exit 1
fi
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"

# LLVM writes extracted bundles alongside its input. Keep /apps read-only.
cp -- "$app" sample
"$objdump" --offloading sample >&2

shopt -s nullglob
objects=(sample.*.hip*-amdgcn-*)
if (( ${#objects[@]} == 0 )); then
    echo "No AMDGPU code objects found in $app" >&2
    exit 1
fi
"$objdump" --disassemble --demangle "${objects[@]}"
