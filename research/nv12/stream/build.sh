#!/bin/sh
# Build on an Apple Silicon Mac with Homebrew zstd and Zig 0.14.1.
set -eu
cd "$(dirname "$0")"
: "${ZSTD_SRC:?set ZSTD_SRC to the source directory of Zstandard 1.5.7}"
: "${MPP_SRC:?set MPP_SRC to the source directory of the pinned Rockchip MPP}"
ZIG=${ZIG:-zig}
ZSTD_PREFIX=${ZSTD_PREFIX:-/opt/homebrew/opt/zstd}
mkdir -p build
out="$PWD/build"
export ZIG_GLOBAL_CACHE_DIR="${ZIG_GLOBAL_CACHE_DIR:-$out/zig-cache}"
export ZIG_LOCAL_CACHE_DIR="${ZIG_LOCAL_CACHE_DIR:-$out/zig-local}"
test -f "$MPP_SRC/inc/rk_mpi.h"
(cd "$ZSTD_SRC/build/single_file_libs" && sh create_single_file_library.sh)
clang -std=c11 -O3 -Wall -Wextra -Werror -dynamiclib -I"$ZSTD_PREFIX/include" tiles.c \
    -L"$ZSTD_PREFIX/lib" -lzstd -o "$out/tiles.dylib"
armcc() {
    "$ZIG" cc -target aarch64-linux-gnu.2.31 -fPIC -O3 "$@"
}
armcc -DZSTD_DISABLE_ASM=1 -c "$ZSTD_SRC/build/single_file_libs/zstd.c" -o "$out/zstd.o"
armcc -shared -s -I"$ZSTD_SRC/lib" tiles.c "$out/zstd.o" -o "$out/tiles.so"
armcc -shared -s -I"$MPP_SRC/inc" venc.c -o "$out/venc.so"
cp "$ZSTD_SRC/LICENSE" "$out/LICENSE.zstd"
