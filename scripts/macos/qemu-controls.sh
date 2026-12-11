#!/bin/bash
# Package a private SDL frontend for the local Espressif emulator.
set -euo pipefail
out="$1"
qemu="${QEMU_ESP32:-$PWD/.build/esp-qemu/qemu/bin/qemu-system-xtensa}"
if [[ ! -x "$qemu" ]]; then qemu="$(command -v qemu-system-xtensa || true)"; fi
rm -f "$out/qemu-system-xtensa" "$out/FisherySDL.dylib"
[[ -x "$qemu" ]] || exit 0
sdl="$(otool -L "$qemu" | awk '/\/libSDL2.*dylib/ { print $1; exit }')"
if [[ ! -f "$sdl" ]]; then
    echo "QEMU controls require Espressif QEMU with SDL2." >&2
    exit 0
fi
clang -dynamiclib -fobjc-arc -framework AppKit scripts/macos/QEMUControls.m \
    -Wl,-reexport_library,"$sdl" -install_name @executable_path/FisherySDL.dylib -o "$out/FisherySDL.dylib"
cp "$qemu" "$out/qemu-system-xtensa"
install_name_tool -change "$sdl" @executable_path/FisherySDL.dylib "$out/qemu-system-xtensa"
codesign --force --sign - "$out/FisherySDL.dylib" "$out/qemu-system-xtensa"
rom="$(dirname "$qemu")/../share/qemu"
if [[ -f "$rom/esp32-v3-rom.bin" ]]; then
    mkdir -p "$out/../Resources/qemu"
    cp "$rom"/esp32-v3-rom*.bin "$out/../Resources/qemu/"
fi
