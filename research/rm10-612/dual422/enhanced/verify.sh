#!/bin/bash
set -euo pipefail
lab=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 -B "$lab/integrate.py" "$1" "$tmp/overlay"
clang -O2 -Wall -Wextra -Werror -fobjc-arc -fsanitize=undefined -I"$tmp/overlay" \
    "$lab/check_metal.m" -framework Metal -framework CoreVideo -framework CoreMedia \
    -framework VideoToolbox -framework Foundation -o "$tmp/check"
python3 -c 'import sys;sys.stdout.buffer.write(bytes([160])*(2304*480*3//2))' |
    ffmpeg -loglevel error -f rawvideo -pix_fmt nv12 -s 2304x480 -i pipe:0 -frames:v 1 \
        -c:v hevc_videotoolbox -b:v 20M -f hevc pipe:1 | "$tmp/check"
