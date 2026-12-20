#!/bin/sh
# SPDX-License-Identifier: GPL-2.0
# Native Linux ARM64 build, no network or on-device dependencies.
set -eu
test "$(uname -sm)" = 'Linux aarch64'
archive=$1
prefix=$2
echo "e70a3335cacacbba0b3a20ec6fecd6783932288ebc8163ad74bcc9606477cae8  $archive" | sha256sum -c -
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -C "$tmp" -xzf "$archive"
patch -d "$tmp/x265_3.5" -p1 --fuzz=0 < "$(dirname "$0")/x265-residual.patch"
cmake -S "$tmp/x265_3.5/source" -B "$tmp/build" -DCMAKE_BUILD_TYPE=Release \
    -DENABLE_SHARED=OFF -DENABLE_CLI=OFF -DENABLE_ASSEMBLY=ON \
    -DENABLE_LIBNUMA=OFF -DHIGH_BIT_DEPTH=OFF -DCMAKE_INSTALL_PREFIX="$prefix"
cmake --build "$tmp/build" --target install --parallel "${JOBS:-4}"
cp "$tmp/x265_3.5/COPYING" "$prefix/COPYING.x265"
touch "$prefix/include/rm10-x265-residual.h"
