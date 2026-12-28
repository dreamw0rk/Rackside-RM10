#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${OUT:?Build the Mac app first}"
lib="$OUT/Prizma.app/Contents/Resources/default.metallib"
tmp=$(mktemp -d "$OUT/cursor-replay.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
clang -O3 -fobjc-arc -Wall -Wextra -Werror -I. tests/CursorReplay.m -framework Foundation -framework Metal -o "$tmp/replay"
clips="${PRIZMA_TEST_CLIPS:-$tmp}"
if [[ -z "${PRIZMA_TEST_CLIPS:-}" ]]; then
    clang -O3 -Wall -Wextra -Werror tests/fixtures/Arrows.c -o "$tmp/Arrows"
fi
for name in alternate held; do
    if [[ -z "${PRIZMA_TEST_CLIPS:-}" ]]; then
        "$tmp/Arrows" "$name" | ffmpeg -nostdin -v error -f rawvideo -s 320x192 -r 120 -pix_fmt nv12 \
            -i pipe:0 -c:v hevc_videotoolbox -bf 0 -g 120 -b:v 4M -realtime 1 -f hevc "$tmp/$name.hevc"
    fi
    echo "$name raw"
    ffmpeg -nostdin -v error -i "$clips/$name.hevc" -pix_fmt nv12 -f rawvideo pipe:1 | "$tmp/replay" "$lib"
    echo "$name text"
    ffmpeg -nostdin -v error -i "$clips/$name.hevc" -pix_fmt nv12 -f rawvideo pipe:1 | "$tmp/replay" "$lib" --text
done
"$tmp/replay" "$lib" --sweep
"$tmp/replay" "$lib" --guards
# Encode the same intersecting positions once for both render modes.
"$tmp/replay" --emit-sweep | ffmpeg -nostdin -v error -f rawvideo -pixel_format nv12 -video_size 320x192 \
    -framerate 120 -i pipe:0 -c:v hevc_videotoolbox -realtime 1 -bf 0 -g 120 -b:v 1.5M -f hevc "$tmp/paths.hevc"
for mode in --encoded --encoded-text;do
    echo "$mode"
    ffmpeg -nostdin -v error -i "$tmp/paths.hevc" -pix_fmt nv12 -f rawvideo pipe:1 | "$tmp/replay" "$lib" "$mode"
done
# Compare the same frames against the original shader, with an optional binary override.
bash tests/reference-metal.sh "$tmp"
ffmpeg -nostdin -v error -i "$tmp/paths.hevc" -pix_fmt nv12 -f rawvideo pipe:1 |
    "$tmp/replay" --compare "$tmp/reference.metallib" "$lib"
