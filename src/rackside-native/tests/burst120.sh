#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${ML_CLIENT:?Set ML_CLIENT to the pinned moonlight-common-c directory}"
: "${OUT:?Run the Mac build first, set OUT to its output directory}"
d="$OUT/timing"
mkdir -p "$d"
for name in Burst FrameFlow; do
    clang -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Werror "tests/$name.c" -o "$d/$name"
    "$d/$name"
done
adapters=../../research/rm10-612/dual422
cp "$OUT/Prizma.app/Contents/Resources/default.metallib" "$d/"
clang -arch arm64 -O3 -fobjc-arc -fblocks -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter \
  -I. -I"$ML_CLIENT/src" -I"$adapters" -I"$adapters/enhanced" tests/Burst120.m Video.m Chroma444.m \
  -framework Cocoa -framework VideoToolbox -framework CoreVideo -framework CoreMedia \
  -framework Metal -framework MetalFX -framework QuartzCore -o "$d/Burst120"
python3 -IB tests/burst120.py "$d" "$@"
