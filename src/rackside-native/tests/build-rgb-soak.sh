#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Isolated, noninstalled probe. Use the pinned and patched Moonlight core.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${OUT:?Set OUT to an empty cache directory}"
: "${ML_CLIENT:?Set ML_CLIENT to the pinned moonlight-common-c checkout}"
mkdir -p "$OUT"
test -z "$(find "$OUT" -mindepth 1 -maxdepth 1 -print -quit)"
export OUT ML_CLIENT
export PRIZMA_RGB_SOAK=1
bash build.sh
ssl=${OPENSSL_ROOT_DIR:-"$(brew --prefix openssl@3)"}
clang -arch arm64 -O2 -fobjc-arc -I. -I"$ML_CLIENT/src" -I"$ssl/include" \
    tests/RGBSession.m Control.m "$OUT/quiet/libmoonlight-common-c.a" \
    "$OUT/quiet/enet/libenet.a" "$ssl/lib/libcrypto.a" -lexpat \
    -framework Cocoa -framework QuartzCore -framework Security -o "$OUT/RGBSession"
codesign --verify --strict "$OUT/Prizma.app"
