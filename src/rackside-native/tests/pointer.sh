#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
clang -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/pointer.c -o "$scratch/trail"
"$scratch/trail"
clang -O2 -fobjc-arc -framework Foundation -framework Metal tests/PointerMetal.m -o "$scratch/pointer"
"$scratch/pointer" --write-fixture "$scratch/y.raw"
if command -v ffmpeg >/dev/null; then
    ffmpeg -v error -f rawvideo -pixel_format gray -video_size 128x96 -i "$scratch/y.raw" \
        -frames:v 1 -pix_fmt yuv420p -c:v hevc_videotoolbox -b:v 2M "$scratch/arrow.hevc"
    ffmpeg -v error -i "$scratch/arrow.hevc" -vf extractplanes=y -frames:v 1 -f rawvideo "$scratch/decoded.raw"
    "$scratch/pointer" --read-fixture "$scratch/decoded.raw"
fi
