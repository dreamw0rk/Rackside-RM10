#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# A synthetic nonactivating 64 x 36 pt panel. Do not run on a sleeping display.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${OUT:?Build the Mac app first}"
: "${ML_CLIENT:?Use the pinned Moonlight source directory}"
dir=$(mktemp -d "$OUT/presentation.XXXXXXXX")
echo "Presentation results in $dir"
cp "$OUT/Prizma.app/Contents/Resources/default.metallib" "$dir/"
bash tests/reference-metal.sh "$dir"
a=../../research/rm10-612/dual422
clang -arch arm64 -O3 -fobjc-arc -fblocks -Wall -Wextra -Werror -Wno-unused-parameter -Wno-unused-function \
    -I. -I"$ML_CLIENT/src" -I"$a" -I"$a/enhanced" tests/PresentedCursor.m Chroma444.m \
    -framework Cocoa -framework VideoToolbox -framework CoreVideo -framework CoreMedia -framework Metal \
    -framework MetalFX -framework QuartzCore -o "$dir/PresentedCursor"
if nm -u "$dir/PresentedCursor" | grep -Eq 'LiSend|CGEventPost';then exit 1;fi
python3 -IB tests/presented_cursor.py "$dir" "$@"
