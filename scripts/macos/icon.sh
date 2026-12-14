#!/bin/bash
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$1" "$root/.build"
xcrun actool --compile "$(cd "$1" && pwd)" --app-icon Fishery --platform macosx \
    --minimum-deployment-target 14.0 --target-device mac \
    --output-partial-info-plist "$root/.build/Fishery-icon.plist" "$root/Artwork/Fishery.icon"
