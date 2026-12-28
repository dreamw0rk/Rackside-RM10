#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run after the native build. Uses an unattached layer and numeric events.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${OUT:?Set OUT to the output directory used for build.sh}"
: "${ML_CLIENT:?Set ML_CLIENT to the pinned moonlight-common-c checkout}"
tmp=$(mktemp -d "$OUT/feedback.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
clang -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined tests/FrameFlow.c -o "$tmp/Flow"
"$tmp/Flow"
cp "$OUT/Prizma.app/Contents/Resources/default.metallib" "$tmp/"
adapters=../../research/rm10-612/dual422
clang -O3 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter \
    -fobjc-arc -fblocks -I. -I"$ML_CLIENT/src" -I"$adapters" -I"$adapters/enhanced" \
    tests/VideoBucket.m Chroma444.m -framework Cocoa -framework VideoToolbox \
    -framework CoreVideo -framework CoreMedia -framework Metal -framework MetalFX \
    -framework QuartzCore -o "$tmp/VideoBucket"
"$tmp/VideoBucket"
if [[ -n "${TRACE:-}" ]]; then
    python3 -IB tests/flow_replay.py "$tmp/Flow" "$TRACE"
fi
