#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")"
root=$PWD
out=${PRIZMA_BUILD:-"$HOME/Library/Caches/local.mindw0rk.Prizma/iOS"}
mkdir -p "$out"
cd "$out"
pin=268247a0165e806bfd842b4adb2442b269213e04
ml=${ML_CLIENT:-"$PWD/upstream"}
if ! test -d "$ml"; then
  git clone https://github.com/moonlight-stream/moonlight-common-c.git "$ml"
  git -C "$ml" checkout --detach "$pin"
  git -C "$ml" submodule update --init --recursive
fi
mkdir -p common
git -C "$ml" archive "$pin" | tar -xf - -C common
for dep in enet nanors; do
  mkdir -p "common/$dep"
  git -C "$ml/$dep" archive "$(git -C "$ml" rev-parse "$pin:$dep")" | tar -xf - -C "common/$dep"
done
python3 -IB "$root/../rackside-native/quiet-core.py" "$PWD/common"
version=3.5.9
archive=openssl.tar.gz
if ! test -s "$archive"; then
  curl -fLsS --retry 2 "https://github.com/openssl/openssl/releases/download/openssl-$version/openssl-$version.tar.gz" -o "$archive"
fi
echo "603f5602e2eef00d77fbd429d34dcd5822bb301757a1bc9cdb24c670f1eb859a  $archive"|shasum -a 256 -c -
tar -xzf "$archive"
base="$PWD"
unset SDKROOT MACOSX_DEPLOYMENT_TARGET
for sdk in iphoneos iphonesimulator; do
  flags=-miphoneos-version-min=17.0
  target=ios64-xcrun
  if test "$sdk" = iphonesimulator; then
    target=iossimulator-arm64-xcrun
    flags=-mios-simulator-version-min=17.0
  fi
  mkdir -p "$sdk"
  cd "$base/$sdk"
  if ! test -s libcrypto.a; then
    perl "$base/openssl-$version/Configure" "$target" "$flags" no-shared no-module no-tests no-apps no-docs no-engine no-dso no-ui-console
    make -j6 build_generated
    make -j6 libcrypto.a
  fi
  sdkroot="$(xcrun --sdk "$sdk" --show-sdk-path)"
  cmake -S "$base/common" -B core -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$sdkroot" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=17.0 -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBUILD_SHARED_LIBS=OFF \
    -DOPENSSL_CRYPTO_LIBRARY="$PWD/libcrypto.a" -DOPENSSL_INCLUDE_DIR="$base/openssl-$version/include" \
    -DEXPAT_INCLUDE_DIR="$sdkroot/usr/include" -DEXPAT_LIBRARY="$sdkroot/usr/lib/libexpat.tbd" \
    -DCMAKE_C_FLAGS="-I$PWD/include"
  cmake --build core -j6
  if nm -u core/CMakeFiles/moonlight-common-c.dir/src/Connection.c.o | grep -q LiSendMouseMoveEvent; then
    echo 'Unexpected input at connection' >&2; exit 1
  fi
  cd "$base"
done
