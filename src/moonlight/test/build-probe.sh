#!/bin/sh
set -eu
: "${ML_CLIENT:?set ML_CLIENT to a checkout of moonlight-common-c with submodules}"
: "${ML_CMAKE:=build/client}"
: "${OPENSSL_ROOT_DIR:=/opt/homebrew/opt/openssl@3}"
cmake -S "$ML_CLIENT" -B "$ML_CMAKE" -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DBUILD_SHARED_LIBS=OFF -DOPENSSL_ROOT_DIR="$OPENSSL_ROOT_DIR"
cmake --build "$ML_CMAKE" -j6
clang -O2 -dynamiclib -I"$ML_CLIENT/src" test/probe.c -Wl,-force_load,"$ML_CMAKE/libmoonlight-common-c.a" "$ML_CMAKE/enet/libenet.a" -L"$OPENSSL_ROOT_DIR/lib" -lcrypto -lexpat -framework CoreFoundation -framework CoreMedia -framework VideoToolbox -framework CoreVideo -o build/probe.dylib
