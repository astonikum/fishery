#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
root="$PWD"
flash="${FISHERY_QEMU_FLASH:-$root/.build/aquarium-qemu.flash}"
[[ "$flash" = /* ]] || flash="$root/$flash"
qemu="${QEMU_ESP32:-qemu-system-xtensa}"
profile="${FISHERY_QEMU_PROFILE:-qemu}"
case "$profile" in qemu|qemu-135|qemu-172) ;; *) exit 2 ;; esac
firmware="$root/.build/firmware-$profile"
if [[ ! -f "$flash" ]]; then
    cd "$firmware"
    "${ESPTOOL:-esptool}" --chip esp32 merge-bin --fill-flash-size 4MB -o "$flash" @flash_args
elif [[ ! -f "$firmware/fishery.bin" ]]; then
    echo "Missing $firmware/fishery.bin" >&2
    exit 1
else
    # Refresh the application slot on each launch and preserve the device's NVS.
    dd if="$firmware/fishery.bin" of="$flash" bs=65536 seek=1 conv=notrunc status=none
fi
exec "$qemu" -machine esp32 -drive "file=$flash,if=mtd,format=raw" \
    -serial "${FISHERY_QEMU_SERIAL:-stdio}" -monitor none -display sdl
