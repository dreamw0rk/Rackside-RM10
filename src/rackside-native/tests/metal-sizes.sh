#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for size in 1920x1080 1920x1200 2304x1440 2560x1440 3440x1440; do
    echo "$size"
    clang -O2 -fobjc-arc -I../../research/rm10-612/dual422 \
        -DRM10_WIDTH="${size%x*}" -DRM10_HEIGHT="${size#*x}" \
        tests/MetalCheck.m -framework Foundation -framework Metal -o "$tmp/check"
    "$tmp/check"
done
