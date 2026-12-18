#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
out=${BENCH_OUT:-"$HOME/Library/Caches/local.rackside.Native/offline"}
ml=${ML_CLIENT:-"$HOME/Library/Caches/local.rackside.Native/build/moonlight-common-c"}
test -f "$ml/src/Limelight.h" || { echo "Set ML_CLIENT to the existing moonlight-common-c directory." >&2; exit 2; }
app="$out/Rackside Bench.app"
mkdir -p "$app/Contents/"{MacOS,Resources}
cat >"$app/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>local.rackside.Bench</string>
<key>CFBundleExecutable</key><string>RacksideBench</string>
<key>CFBundleName</key><string>Rackside Bench</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleVersion</key><string>10</string>
<key>CFBundleShortVersionString</key><string>0.10</string>
<key>LSUIElement</key><true/>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
if [[ ! -f "$out/scene.rnb" ]]; then
    python3 -IB offline/fixture.py "$out/scene.tmp"
    mv "$out/scene.tmp" "$out/scene.rnb"
fi
cp -X Video.metal offline/*.us "$out/scene.rnb" "$app/Contents/Resources/"
adapters=../../research/rm10-612/dual422
clang -DRN_OFFLINE_BENCH=1 -arch arm64 -O3 -fobjc-arc -fblocks -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
    -I. -I"$ml/src" -I"$adapters" -I"$adapters/enhanced" offline/Bench.m Video.m Chroma444.m \
    -framework Cocoa -framework VideoToolbox -framework CoreVideo -framework CoreMedia \
    -framework Metal -framework MetalFX -framework QuartzCore -o "$app/Contents/MacOS/RacksideBench"
codesign --force --sign - --identifier local.rackside.Bench "$app"
codesign --verify --strict "$app"
