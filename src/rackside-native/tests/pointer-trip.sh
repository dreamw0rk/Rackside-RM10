#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Brief nonactivating synthetic corner panel; no physical input.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${OUT:?Set OUT to the Mac build directory}"
: "${ML_CLIENT:?Use the pinned moonlight-common-c checkout}"
tmp=$(mktemp -d "$OUT/movement.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
a=../../research/rm10-612/dual422
cp "$OUT/Prizma.app/Contents/Resources/default.metallib" "$tmp"
clang -O2 -fobjc-arc -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter \
 -I. -I"$a" -I"$a/enhanced" -I"$ML_CLIENT/src" tests/PointerTrip.m Input.m Chroma444.m KeyboardTools.m \
 -framework Cocoa -framework VideoToolbox -framework CoreVideo -framework CoreMedia -framework Metal -framework MetalFX -framework QuartzCore -o "$tmp/trip"
if nm -u "$tmp/trip" | grep -q LiSend; then exit 1; fi
if [[ "$#" == 0 ]]; then
    "$tmp/trip"
elif [[ "$#" == 1 && ( "$1" == --hevc || "$1" == --nonstandard || "$1" == --fast || "$1" == --lag || "$1" == --lag-fast ) ]]; then
    if [[ "$1" != --hevc && "$1" != --lag ]]; then export PZ_SYNTHETIC_SHAPE=1; fi
    if [[ "$1" == --fast || "$1" == --lag-fast ]]; then export PZ_TEST_FAST_POINTER=1; fi
    if [[ "$1" == --lag || "$1" == --lag-fast ]]; then export PZ_TEST_LAG=1; fi
    "$tmp/trip" --nv12 | ffmpeg -nostdin -v error -f rawvideo -pixel_format nv12 -video_size 1920x1080 \
        -framerate 120 -i pipe:0 -c:v hevc_videotoolbox -realtime 1 -bf 0 -g 120 -b:v 12M \
        -bsf:v hevc_metadata=aud=insert -f hevc "$tmp/arrow.hevc"
    python3 -IB - "$tmp" <<'PY_CLIP'
import sys
from pathlib import Path
sys.path.insert(0, str(Path("tests").resolve()))
from burst120 import pack_clip

d = Path(sys.argv[1])
pack_clip((d / "arrow.hevc").read_bytes(), d / "arrow.rnb", 19)
PY_CLIP
    "$tmp/trip" "$tmp/arrow.rnb"
else
    echo "Usage: bash tests/pointer-trip.sh [--hevc|--nonstandard|--fast|--lag|--lag-fast]" >&2
    exit 2
fi
