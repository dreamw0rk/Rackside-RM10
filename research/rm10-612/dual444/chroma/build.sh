#!/bin/bash
# Run from outside the source tree, next to the private SDK files or a staging area.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
: "${ZIG:=zig}" "${MPP_SRC:?}" "${RM10_LIB:?}" "${RKNN_SDK:?}" "${RGA_SDK:?}"
common=(cc -target aarch64-linux-gnu.2.31 -O3 -Wall -Wextra -Werror)
"$ZIG" "${common[@]}" -isystem "$RGA_SDK" -I"$RKNN_SDK" "$here/worker.c" \
    -L"$RKNN_SDK" -lrknnrt -Wl,-rpath,'$ORIGIN' -ldl -o chroma-npu
"$ZIG" "${common[@]}" -DRM10_WIDE444 "$here/fixture.c" -lm -o fixture
for phases in 01210 013130 145541; do
    flags=(-DCHROMA_BENCH)
    if [[ $phases != 01210 ]]; then flags+=(-DCHROMA_NPU); fi
    "$ZIG" "${common[@]}" -DRM10_WIDE444 "${flags[@]}" "-DCHROMA_PHASES=\"$phases\"" \
        -I"$here/../../dual422" -I"$MPP_SRC/inc" "$here/../sender.c" -L"$RM10_LIB" \
        -lrockchip_mpp -lpthread -o "sender-$phases"
done
