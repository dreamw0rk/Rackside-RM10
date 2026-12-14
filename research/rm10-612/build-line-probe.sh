#!/bin/sh
# Build only, no hardware access.
set -eu
lab=$(cd "$(dirname "$0")" && pwd)
: "${MPP_SRC:?set MPP_SRC to the matching Rockchip MPP source}"
: "${RM10_LIB:?set RM10_LIB to the ARM64 library directory}"
: "${ZIG:=zig}"
test -f "$MPP_SRC/inc/rk_mpi.h"
test -f "$RM10_LIB/librockchip_mpp.so"
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -Wall -Wextra -Werror \
    -I"$MPP_SRC/inc" "$lab/line-probe.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread \
    -o "${1:-line-probe}"
