#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -eu
cd "$(dirname "$0")/.."
export OUT="${OUT:-$HOME/Library/Caches/local.mindw0rk.Prizma/build}"
export OPENSSL_ROOT_DIR="${OPENSSL_ROOT_DIR:-$(brew --prefix openssl@3)}"
export ML_CLIENT="${ML_CLIENT:-$OUT/moonlight-common-c}"
S=$(mktemp -d "$OUT/ui.XXXXXXXX")
clang -fobjc-arc -Wall -Wextra -Werror -I. tests/profiles.m Profiles.m ../prizma-ios/Connections.m ProfileRoute.m -framework Cocoa -o "$S/ProfilesTest"
"$S/ProfilesTest" "${S##*/}" create
"$S/ProfilesTest" "${S##*/}" read
python3 -IB tests/ui.py "$S"
adapters=../../research/rm10-612/dual422
clang -fobjc-arc -fblocks -O2 -I. -I"$ML_CLIENT/src" -I"$OPENSSL_ROOT_DIR/include" -I"$adapters" -I"$adapters/enhanced" "$S/UI.m" DevicePane.m TextCapture.m SessionStrip.m ConnectionSidebar.m Profiles.m ../prizma-ios/Connections.m ProfileRoute.m Control.m Stream.m Video.m Chroma444.m Input.m KeyboardTools.m KeyboardPanels.m Workspace.m "$OUT/quiet/libmoonlight-common-c.a" "$OUT/quiet/enet/libenet.a" "$OPENSSL_ROOT_DIR/lib/libcrypto.a" -lexpat -framework Cocoa -framework WebKit -framework Vision -framework CoreImage -framework Carbon -framework Security -framework VideoToolbox -framework CoreVideo -framework CoreMedia -framework Metal -framework MetalFX -framework QuartzCore -o "$S/UITest"
cp Video.metal "$S/"
cd "$S"
./UITest
echo "AppKit panels and shortcuts passed. Snapshots in $S"
