#!/bin/sh
set -eu
here=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
tiles="$here/../../research/nv12/stream"
: "${ZSTD_SRC:?absolute path to zstd-1.5.7}"
: "${ZIG:=zig}"
build="${1:-$here/build}"
mkdir -p "$build"
# Use the single-threaded build for the browser. LTO drops compressor-only functions.
sed '/^#define ZSTD_MULTITHREAD$/d' "$ZSTD_SRC/build/single_file_libs/zstd.c" > "$build/single.c"
"$ZIG" cc -target wasm32-wasi -mexec-model=reactor -O3 -flto -DNDEBUG \
    -DZSTD_DISABLE_ASM=1 -I"$tiles" -I"$ZSTD_SRC/lib" \
    "$here/web/decode.c" "$build/single.c" \
    -Wl,--export=prepare,--export=capacity,--export=reconstruct,--max-memory=100663296 \
    -Wl,--strip-all,-z,stack-size=1048576 -o "$build/hybrid.wasm"
cp "$ZSTD_SRC/LICENSE" "$build/LICENSE.zstd"
