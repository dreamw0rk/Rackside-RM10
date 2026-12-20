#!/bin/bash
set -eu
here=$(cd "$(dirname "$0")" && pwd)
: "${ZIG:=zig}" "${MPP_SRC:?}" "${RM10_LIB:?}"
"$ZIG" cc -target aarch64-linux-musl -O2 -Wall -Wextra -Werror -static -s "$here/../rgb888/grab.c" -o grab
"$ZIG" cc -target aarch64-linux-musl -O2 -Wall -Wextra -Werror -static -s -DRM10_WIDE444 "$here/../rgb888/grab.c" -o grab-wide
"$ZIG" cc -target aarch64-linux-musl -O3 -Wall -Wextra -Werror -static -s "$here/probe.c" -o probe
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -DRM10_ASYNC444 -Wall -Wextra -Werror -I"$here/../dual422" -I"$MPP_SRC/inc" \
    "$here/sender.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -o sender
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -DRM10_ASYNC444 -DRM10_WIDE444 -Wall -Wextra -Werror -I"$here/../dual422" -I"$MPP_SRC/inc" \
    "$here/sender.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -o sender-wide
