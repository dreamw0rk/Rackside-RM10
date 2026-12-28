#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Render connection screens inside an isolated, hidden Mac Catalyst host.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
root=$PWD
work=$(mktemp -d "${TMPDIR:-/tmp}/prizma-preview.XXXXXXXX")
app="$work/Preview.app"
mkdir -p "$app/Contents/"{MacOS,Resources}
cp Tests/Preview.plist "$app/Contents/Info.plist"
python3 -IB - >"$work/Preview.m" <<'PY'
from pathlib import Path

# Include the production table controllers, leaving out session and app entry points.
detail = Path("Mobile.m").read_text()
listing = Path("ConnectionList.m").read_text()
print(Path("Tests/PreviewHost.inc").read_text())
print(detail[detail.index("@implementation PRConnectionDetails"):detail.index("@interface PhoneScene")]
      .replace("UIApplication.sharedApplication.protectedDataAvailable", "YES"))
print(listing[listing.index("void PRRemoveConnection"):]
      .replace("NSUserDefaults.standardUserDefaults", "sandbox")
      .replace("UIApplication.sharedApplication.protectedDataAvailable", "YES"))
print(Path("ConnectionEditor.m").read_text())
print(Path("Tests/Preview.inc").read_text())
PY
sdk=$(xcrun --sdk macosx --show-sdk-path)
support="$sdk/System/iOSSupport"
xcrun --sdk macosx clang -target arm64-apple-ios17.0-macabi -isysroot "$sdk" \
    -iframework "$support/System/Library/Frameworks" -isystem "$support/usr/include" \
    -F"$support/System/Library/Frameworks" -L"$support/usr/lib" \
    -fobjc-arc -fblocks -Werror=format -Wno-deprecated-declarations -I"$root" -I../rackside-native \
    "$work/Preview.m" PhoneDesign.m Connections.m -framework UIKit -framework Foundation \
    -framework CoreGraphics -framework QuartzCore -o "$app/Contents/MacOS/Preview"
for f in Assets.xcassets/*.imageset/*-2x.png; do
    name=${f##*/}
    cp "$f" "$app/Contents/Resources/${name%-2x.png}@2x.png"
done
codesign --force -s - "$app"
cd "$work"
"$app/Contents/MacOS/Preview"
shots=("$work"/*.png)
test "${#shots[@]}" -eq 12
echo "UIKit previews in $work"
