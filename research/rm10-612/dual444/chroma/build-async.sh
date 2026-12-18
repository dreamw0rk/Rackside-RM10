#!/bin/bash
# Build a wide session sender plus the three HDMI probes, outside the source tree.
# No RKNN, RGA or NPU service required.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
: "${ZIG:=zig}" "${MPP_SRC:?}" "${RM10_LIB:?}"
common=(cc -target aarch64-linux-gnu.2.31 -O3 -Wall -Wextra -Werror
        -DRM10_WIDE444 -DRM10_ASYNC444 -I"$here/../../dual422" -I"$MPP_SRC/inc")
sources=("$here/../sender.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread)
"$ZIG" "${common[@]}" "${sources[@]}" -o sender-wide-async
for phases in 6776 8998 9; do
    flags=(-DCHROMA_BENCH "-DCHROMA_PHASES=\"$phases\"")
    if [[ $phases != 9 ]]; then flags+=(-DRM10_SINGLE_PENDING); fi
    "$ZIG" "${common[@]}" "${flags[@]}" "${sources[@]}" -o "sender-$phases"
done
