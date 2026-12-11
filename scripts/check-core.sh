#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p .build
cc -std=c17 -Wall -Wextra -Werror -I Sources/FishCore/include \
  scripts/check_core.c Sources/FishCore/fish.c Sources/FishCore/aquarium.c -lm -o .build/check-core
.build/check-core
