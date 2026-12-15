#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
: "${ZIG:=zig}" "${MPP_SRC:?}" "${RM10_LIB:?}" "${RKNN_SDK:?}"
: "${ROI_DIR:=/run/rm10-roi}"
set -- cc -target aarch64-linux-gnu.2.31 -O3 -Wall -Wextra -Werror
if [ "${RM10_GRID:-0}" = 1 ]; then
    : "${RGA_SDK:?Set RGA_SDK to the directory containing im2d.h}"
    set -- "$@" -isystem "$RGA_SDK" -DVE_BLOCK422=1 -DVE_ROI_RGA=1
    "$ZIG" "$@" "-DROI_DIR=\"$ROI_DIR\"" "$here/test-rga.c" -ldl -o test-rga
    for loop in refx gridx; do
        "$ZIG" "$@" -I"$MPP_SRC/inc" "-DRM10_SYNTHETIC_LOOP=\"$ROI_DIR/$loop.loop\"" \
            "$here/replay.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -o "$loop-replay"
    done
fi
"$ZIG" "$@" -I"$RKNN_SDK" "$here/worker.c" -L"$RKNN_SDK" -lrknnrt -Wl,-rpath,'$ORIGIN' -o roi-worker
"$ZIG" "$@" -I"$MPP_SRC/inc" -DVE_ADAPTIVE=1 -DVE_NPU_ROI=1 "-DROI_DIR=\"$ROI_DIR\"" \
  "$here/../picture-probe.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -ldl -o picture-roi
"$ZIG" "$@" -I"$MPP_SRC/inc" "-DROI_DIR=\"$ROI_DIR\"" \
  "$here/fixture.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -ldl -o fixture
