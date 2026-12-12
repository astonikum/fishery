#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
profile="${1:-240}"
out="$PWD/.build/firmware-$profile"
dev=OFF
if [[ "$profile" == *-dev ]]; then dev=ON; profile="${profile%-dev}"; fi
qemu=OFF
defaults="sdkconfig.defaults"
case "$profile" in
  240) panel=0 ;;
  135) panel=1 ;;
  172) panel=2 ;;
  qemu|qemu-135|qemu-172)
    qemu=ON
    defaults="$defaults;sdkconfig.qemu.defaults"
    case "$profile" in
      qemu) panel=0 ;;
      qemu-135) panel=1 ;;
      qemu-172) panel=2 ;;
    esac
    ;;
  *) echo "Usage: $0 [240|135|172|qemu|qemu-135|qemu-172] (append -dev for developer tools)" >&2; exit 2 ;;
esac
idf.py -B "$out" -D "SDKCONFIG=$out/sdkconfig" -D IDF_TARGET=esp32 \
  -D "SDKCONFIG_DEFAULTS=$defaults" -D "FISH_PANEL=$panel" -D "FISH_QEMU=$qemu" -D "FISH_DEV=$dev" build
