#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
out=${OUT:-"$HOME/Library/Caches/local.mindw0rk.Prizma/build"}
ml=${ML_CLIENT:-"$out/moonlight-common-c"}
ssl=${OPENSSL_ROOT_DIR:-"$(brew --prefix openssl@3)"}
opus=${OPUS_ROOT_DIR:-"$(brew --prefix opus)"}
revision=268247a0165e806bfd842b4adb2442b269213e04
mkdir -p "$out"
if [[ ! -d "$ml" ]]; then
    git clone https://github.com/moonlight-stream/moonlight-common-c.git "$ml"
    git -C "$ml" checkout --detach "$revision"
    git -C "$ml" submodule update --init --recursive
fi
[[ $(git -C "$ml" rev-parse HEAD) == "$revision" && -f "$ml/enet/CMakeLists.txt" ]] || {
    echo "Need moonlight-common-c $revision with submodules" >&2
    exit 1
}
export MACOSX_DEPLOYMENT_TARGET="$(sw_vers -productVersion | cut -d. -f1).0"
# Build the pinned files in isolation. Leave the upstream checkout intact.
# Do not send the synthetic mouse wake-up gesture on KVM connections.
source_dir="$out/core-source"
mkdir -p "$source_dir"
git -C "$ml" archive "$revision" | tar -xf - -C "$source_dir"
for dep in enet nanors; do
    commit=$(git -C "$ml" rev-parse "$revision:$dep")
    mkdir -p "$source_dir/$dep"
    git -C "$ml/$dep" archive "$commit" | tar -xf - -C "$source_dir/$dep"
done
python3 -IB quiet-core.py "$source_dir" --mac-ingress
cmake -S "$source_dir" -B "$out/quiet" -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DBUILD_SHARED_LIBS=OFF -DOPENSSL_ROOT_DIR="$ssl" -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build "$out/quiet" -j6
# Guard against accidentally linking the original wake-up code.
if nm -u "$out/quiet/CMakeFiles/moonlight-common-c.dir/src/Connection.c.o" | grep -q LiSendMouseMoveEvent; then
    echo 'Unexpected automatic mouse input' >&2
    exit 1
fi
app="$out/Prizma.app"
adapters=../../research/rm10-612/dual422
mkdir -p "$app/Contents/"{MacOS,Resources,Helpers}
# One stdio process per agent client. Never auto-register a server.
helper="$app/Contents/Helpers/prizma-mcp"
clang -arch arm64 -O2 -fobjc-arc -fblocks -Wall -Wextra -Werror \
    agent/Stdio.m agent/Tools.m -framework Foundation -framework Security -o "$helper"
codesign --force --sign - --identifier local.mindw0rk.Prizma.mcp "$helper"
codesign --verify --strict "$helper"
# Bundle only the admin runtime, never a configured profile or SSH material.
admin=${PRIZMA_ADMIN_SRC:-"$PWD/../prizma-admin"}
panel="$app/Contents/Resources/panel"
mkdir -p "$panel/public"
cp device_bridge.py "$admin"/{server.py,device.py,read.sh,diagnostics.sh} "$panel/"
cp "$admin"/public/{app.js,index.html,style.css,front.png,mark.svg} "$panel/public/"
cp "../../LICENSES/AGPL-3.0-or-later.txt" "$app/Contents/Resources/Prizma-Web-AGPL.txt"
cp Info.plist "$app/Contents/"
plutil -replace LSMinimumSystemVersion -string "$MACOSX_DEPLOYMENT_TARGET" "$app/Contents/Info.plist"
mkdir -p "$out/Prizma.iconset"
clang -O2 -fobjc-arc tools/AppIcon.m -framework Cocoa -o "$out/RenderIcon"
"$out/RenderIcon" "$out/Prizma.iconset" ../prizma-ios/Assets.xcassets/AppIcon.appiconset/Prizma.png
iconutil -c icns "$out/Prizma.iconset" -o "$app/Contents/Resources/Prizma.icns"
cp Video.metal "$app/Contents/Resources/"
xcrun -sdk macosx metal -O2 -c Video.metal -o "$out/Video.air"
xcrun -sdk macosx metallib "$out/Video.air" -o "$app/Contents/Resources/default.metallib"
cp "$ml/LICENSE.txt" "$app/Contents/Resources/Moonlight.txt"
cp "$ml/enet/LICENSE" "$app/Contents/Resources/ENet.txt"
cp "$ml/nanors/LICENSE" "$app/Contents/Resources/nanors.txt"
cp "$opus/COPYING" "$app/Contents/Resources/Opus.txt"
cp "$ssl/LICENSE.txt" "$app/Contents/Resources/OpenSSL.txt"
# Only a separate lab bundle may extend the measurement window.
soak_flag=()
if [[ ${PRIZMA_RGB_SOAK:-0} == 1 ]]; then
    soak_flag=(-DPRIZMA_RGB_SOAK=1)
fi
clang ${soak_flag[@]+"${soak_flag[@]}"} -arch arm64 -O3 -fobjc-arc -fblocks -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
    -DRN_HDMI_AUDIO=1 -I"$opus/include" -I"$ml/src" -I"$ssl/include" -I"$adapters" -I"$adapters/enhanced" \
    -I. App.m agent/Session.m agent/Channel.m agent/Tools.m DevicePane.m TextCapture.m SessionStrip.m PrizmaStyle.m Preferences.m ConnectionSidebar.m Profiles.m ../prizma-ios/Connections.m ProfileRoute.m Control.m Stream.m Video.m Chroma444.m Input.m KeyboardTools.m KeyboardPanels.m Workspace.m "$out/quiet/libmoonlight-common-c.a" "$out/quiet/enet/libenet.a" \
    "$opus/lib/libopus.a" -framework AudioToolbox "$ssl/lib/libcrypto.a" -lexpat -framework Cocoa -framework SystemConfiguration -framework WebKit -framework Vision -framework CoreText -framework CoreImage -framework Carbon -framework Security -framework VideoToolbox \
    -framework CoreVideo -framework CoreMedia -framework Metal -framework MetalFX -framework QuartzCore \
    -o "$app/Contents/MacOS/Prizma"
# A File Provider can attach FinderInfo to a new .app in Documents.
# Strip just this metadata on the generated bundle before signing it.
if xattr -p com.apple.FinderInfo "$app" >/dev/null 2>&1; then
    xattr -d com.apple.FinderInfo "$app"
fi
codesign --force --sign - --identifier local.mindw0rk.Prizma.unified "$app"
codesign --verify --deep --strict "$app"
echo "$app"
