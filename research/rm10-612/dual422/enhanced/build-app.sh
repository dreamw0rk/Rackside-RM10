#!/bin/bash
# Build in a NEW directory. Never replace another application or import its keys.
set -euo pipefail
unset AR
lab=$(cd "$(dirname "$0")" && pwd)
: "${1:?Usage: build-app.sh NEW_BUILD_DIRECTORY}"
case "${RM10_MAC_COLOR:-422}" in
    422) name="Moonlight RM10.app"; smoke="$lab/smoke_app.py" ;;
    444) name="Moonlight RM10 444.app"; smoke="$lab/../../dual444/smoke.py" ;;
    *) echo "Choose 422 or 444" >&2; exit 2 ;;
esac
mkdir "$1"
cd "$1"
root=$PWD
git clone --branch v1.3.9 --single-branch --depth=1 \
    https://github.com/skyhua0224/moonlight-macos-enhanced.git src
cd src
test "$(git rev-parse HEAD)" = 6ddea7b0e982d4cbebef8b9f301bf7eebb62ecfd
git submodule update --init --recursive
test "$(git -C moonlight-common/moonlight-common-c rev-parse HEAD)" = 56ab00679b59d8dd82853c8226a1e36372da79b7
git apply --unidiff-zero "$lab/rm10-macos.patch"
cp "$lab"/RM10*.h "$lab"/../{extension,residual,vt422}.h Limelight/Stream/
if [[ ${RM10_MAC_COLOR:-422} == 444 ]]; then
    python3 -B "$lab/../../dual444/client.py" "$PWD"
fi
get_zip() {
    curl --fail --show-error --location --retry 2 "$1" -o "$root/$2.zip"
    printf '%s  %s\n' "$3" "$root/$2.zip" | shasum -a 256 -c -
}
get_zip 'https://github.com/coofdy/moonlight-mobile-deps/releases/download/latest/moonlight-apple-xcframeworks.zip' xc \
    bfb271788a41664ae1764115907e544fb160a175412d5ebfb96bc29a5deb97cb
get_zip 'https://github.com/sparkle-project/Sparkle/releases/download/2.10.0/Sparkle-for-Swift-Package-Manager.zip' spm \
    17e28312b8e18ab7cdbbe09a6fb28cc55a5479ec6c371dbc07cdecd2a14fd959
unzip -q "$root/xc.zip" -d xcframeworks
unzip -q "$root/spm.zip" 'Sparkle.xcframework/*' LICENSE -d xcframeworks/Sparkle
cp "$lab/Sparkle.swift" xcframeworks/Sparkle/Package.swift
ARCHS=arm64 bash scripts/build_openssl.sh
sed -e 's/meson ninja nasm;/meson ninja;/' -e 's/arm64 x86_64;/arm64;/' \
    -e 's/^lipo -create .*/cp "$WORK\/build-arm64\/src\/libdav1d.a" "$OUT\/lib\/libdav1d.a"/' \
    scripts/build_dav1d.sh >scripts/build_arm_dav.sh
bash scripts/build_arm_dav.sh
xcodebuild -project Moonlight.xcodeproj -scheme "Moonlight for macOS" \
    -configuration Release -derivedDataPath "$root/out" -destination 'platform=macOS,arch=arm64' \
    ARCHS=arm64 ONLY_ACTIVE_ARCH=YES CODE_SIGN_IDENTITY="-" CODE_SIGNING_REQUIRED=NO \
    CODE_SIGNING_ALLOWED=NO BUILD_NUMBER=17261 MARKETING_VERSION=1.3.9 \
    UPDATE_DISPLAY_VERSION=1.3.9-RM10 SPARKLE_ED_PUBLIC_KEY="" SPARKLE_FEED_URL="" build
app="$root/$name"
ditto --norsrc --noextattr "$root/out/Build/Products/Release/Moonlight RM10.app" "$app"
sed 's/std.skyhua.MoonlightMacEnhanced/local.rackside.RM10Enhanced/g' scripts/sign_app_bundle.py >"$root/sign.py"
python3 -B "$root/sign.py" "$app" --entitlements "$PWD/Moonlight.entitlements" \
    --extension-entitlements "$PWD/FileProviderExtension/FileProvider.entitlements"
codesign --verify --deep --strict --verbose=2 "$app"
cd "$root"
EXE="$app/Contents/MacOS/Moonlight RM10" python3 -B "$smoke"
