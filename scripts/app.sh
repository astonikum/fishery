#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -z "${DEVELOPER_DIR:-}" && -d /Applications/Xcode.app/Contents/Developer ]]; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
fi
swift build -c release
app="$PWD/.build/Fishery.app"
mkdir -p "$app/Contents/MacOS"
cp "$(swift build -c release --show-bin-path)/Fishery" "$app/Contents/MacOS/"
cat > "$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleExecutable</key><string>Fishery</string>
  <key>CFBundleIdentifier</key><string>local.fishery.manager</string>
  <key>CFBundleIconFile</key><string>Fishery</string>
  <key>CFBundleIconName</key><string>Fishery</string>
  <key>CFBundleName</key><string>Fishery</string>
  <key>CFBundleDevelopmentRegion</key><string>en</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>0.9.0</string>
  <key>CFBundleVersion</key><string>900</string>
  <key>NSLocalNetworkUsageDescription</key><string>Find nearby Fishery aquariums and sync friends on your local network.</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
if tool="$(command -v esptool)"; then
    /usr/libexec/PlistBuddy -c "Add :FisheryEsptool string $tool" "$app/Contents/Info.plist"
fi
bash scripts/macos/icon.sh "$app/Contents/Resources"
bash scripts/macos/qemu-controls.sh "$app/Contents/MacOS"
for profile in qemu qemu-dev qemu-135 qemu-135-dev qemu-172 qemu-172-dev; do
    source_dir=".build/firmware-$profile"
    [[ -f "$source_dir/ota_data_initial.bin" ]] || continue
    boot="$app/Contents/Resources/esp32-boot"
    mkdir -p "$boot/bootloader" "$boot/partition_table"
    for file in bootloader/bootloader.bin partition_table/partition-table.bin ota_data_initial.bin; do
        cp "$source_dir/$file" "$boot/$file"
    done
    break
done
codesign --force --sign - "$app"
open "$app"
