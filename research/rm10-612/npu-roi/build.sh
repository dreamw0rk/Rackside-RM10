#!/bin/sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
: "${ZIG:=zig}" "${MPP_SRC:?}" "${RM10_LIB:?}" "${RKNN_SDK:?}"
: "${ROI_DIR:=/run/rm10-roi}"
set -- cc -target aarch64-linux-gnu.2.31 -O3 -Wall -Wextra -Werror
"$ZIG" "$@" -I"$RKNN_SDK" "$here/worker.c" -L"$RKNN_SDK" -lrknnrt -Wl,-rpath,'$ORIGIN' -o roi-worker
"$ZIG" "$@" -I"$MPP_SRC/inc" -DVE_ADAPTIVE=1 -DVE_NPU_ROI=1 "-DROI_DIR=\"$ROI_DIR\"" \
  "$here/../picture-probe.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -o picture-roi
"$ZIG" "$@" -I"$MPP_SRC/inc" "-DROI_DIR=\"$ROI_DIR\"" \
  "$here/fixture.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -o fixture
