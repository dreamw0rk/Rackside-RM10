#!/bin/sh
# Build only, no hardware access.
set -eu
lab=$(cd "$(dirname "$0")" && pwd)
: "${ZIG:=zig}"
size=${RM10_SIZE:-2304x1440}
case "$size" in
    1920x1080|1920x1200|2304x1440|2560x1440|3440x1440) ;;
    *) echo "Unsupported ISP size" >&2; exit 2 ;;
esac
geometry="-DRM10_WIDTH=${size%x*} -DRM10_HEIGHT=${size#*x}"
if [ "${RM10_PROBE:-}" = isp-source ]; then
    exec "$ZIG" cc -target aarch64-linux-gnu.2.31 $geometry -O2 -Wall -Wextra -Werror \
        "$lab/isp-source.c" -o "${1:-isp-source}"
fi
: "${MPP_SRC:?set MPP_SRC to the matching Rockchip MPP source}"
: "${RM10_LIB:?set RM10_LIB to the ARM64 library directory}"
test -f "$MPP_SRC/inc/rk_mpi.h"
test -f "$RM10_LIB/librockchip_mpp.so"
case "${RM10_PROBE:-line-probe}" in
    line-probe|online-probe|picture-probe|picture-fixture|text-fixture|inter-fixture) name="${RM10_PROBE:-line-probe}" ;;
    *) echo "Unknown RM10 probe" >&2; exit 2 ;;
esac
case "${RM10_HEVC_TEXT:-0}:$name" in
    0:*) text_flag= ;;
    1:picture-probe|1:text-fixture) text_flag=-DVE_HEVC_TEXT=1 ;;
    *) echo "RM10_HEVC_TEXT=1 requires picture-probe or text-fixture" >&2; exit 2 ;;
esac
case "${RM10_HEVC_ADAPTIVE:-0}:$name" in
    0:*) adaptive_flag= ;;
    1:picture-probe) adaptive_flag=-DVE_ADAPTIVE=1
        if [ "${RM10_BLOCK422:-0}" = 1 ]; then geometry="$geometry -DVE_BLOCK422=1"; fi ;;
    *) echo "RM10_HEVC_ADAPTIVE=1 requires picture-probe" >&2; exit 2 ;;
esac
case "${RM10_HEVC_REUSE:-0}:$adaptive_flag" in
    0:*) reuse_flag= ;;
    1:-DVE_ADAPTIVE=1) reuse_flag=-DVE_REUSE422=1 ;;
    *) echo "RM10_HEVC_REUSE=1 requires RM10_HEVC_ADAPTIVE=1" >&2; exit 2 ;;
esac
case "${RM10_HEVC_SCHEDULE:-0}:$reuse_flag" in
    0:*) schedule_flag= ;;
    1:-DVE_REUSE422=1) schedule_flag=-DVE_ISP_SCHEDULE=1 ;;
    *) echo "RM10_HEVC_SCHEDULE=1 needs the adaptive reuse build" >&2; exit 2 ;;
esac
case "${RM10_CPU422:-0}:$name:$schedule_flag:${RM10_BLOCK422:-0}" in
    0:*) ;;
    1:picture-probe:-DVE_ISP_SCHEDULE=1:1)
        : "${RM10_X265:?set RM10_X265 to the static 8-bit Linux ARM64 x265 prefix}"
        test -f "$RM10_X265/lib/libx265.a"
        test -f "$RM10_X265/include/x265.h"
        test -f "$RM10_X265/include/rm10-x265-residual.h" || {
            echo "Use dual422/build-x265.sh for the bounded intra search" >&2; exit 2
        }
        # The target MPP DSO uses a newer Buildroot glibc than the build host.
        # Resolve its indirect imports on the target. All object imports and
        # x265 itself must still resolve at static link time.
        "${RM10_CPU_CC:-cc}" $geometry -O3 -Wall -Wextra -Werror \
            $text_flag $adaptive_flag $reuse_flag $schedule_flag -DVE_CPU422=1 \
            -I"$MPP_SRC/inc" -I"$RM10_X265/include" "$lab/$name.c" \
            -Wl,--allow-shlib-undefined -L"$RM10_LIB" -lrockchip_mpp \
            "$RM10_X265/lib/libx265.a" -lstdc++ -lm -lpthread -ldl -s -o "${1:-$name}"
        deps=$(LC_ALL=C "${RM10_READELF:-readelf}" -d "${1:-$name}")
        if printf '%s\n' "$deps" | grep -E 'NEEDED.*lib(x265|numa)'; then
            echo "Unexpected dynamic x265/NUMA dependency" >&2; exit 2
        fi
        exit 0 ;;
    *) echo "RM10_CPU422=1 needs the adaptive scheduled grid profile" >&2; exit 2 ;;
esac
"$ZIG" cc -target aarch64-linux-gnu.2.31 $geometry -O3 -Wall -Wextra -Werror \
    $text_flag $adaptive_flag $reuse_flag $schedule_flag -I"$MPP_SRC/inc" "$lab/$name.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread \
    -o "${1:-$name}"
