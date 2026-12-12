#!/bin/bash
# Package the twelve application images. Boot files belong to the installer.
set -euo pipefail
cd "$(dirname "$0")/.."
out="${1:-$PWD/.build/firmware-bin}"
mkdir -p "$out"
for size in 240 135 172; do
    guest=qemu
    if [[ "$size" != 240 ]]; then guest="qemu-$size"; fi
    for suffix in "" "-dev"; do
        for profile in "$size" "$guest"; do
            scripts/build-firmware.sh "$profile$suffix"
            prefix=fishery
            if [[ "$profile" == "$guest" ]]; then prefix=fishery-virtual; fi
            cp ".build/firmware-$profile$suffix/fishery.bin" "$out/$prefix-$size$suffix.bin"
        done
    done
done
