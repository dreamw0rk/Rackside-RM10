#!/bin/sh
# Local builds only. No access to HDMI or Moonlight.
set -eu
lab=$(cd "$(dirname "$0")" && pwd)
: "${ZIG:=zig}" "${MPP_SRC:?}" "${RM10_LIB:?}"
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -Wall -Wextra -Werror -I"$MPP_SRC/inc" \
    "$lab/sender.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -o sender
"$ZIG" cc -target aarch64-linux-gnu.2.31 -DDMA_REPLAY -O3 -Wall -Wextra -Werror -I"$MPP_SRC/inc" \
    "$lab/sender.c" -L"$RM10_LIB" -lrockchip_mpp -lpthread -o ring
clang -O2 -Wall -Wextra -Werror -fsanitize=address,undefined "$lab/check.c" -o check
./check
clang -O2 -Wall -Wextra -Werror -fsanitize=address,undefined "$lab/check_sei.c" -o check_sei
./check_sei
clang -O2 -Wall -Wextra -Werror -fsanitize=address,undefined "$lab/test-grid.c" -o test-grid
./test-grid
"$ZIG" cc -target aarch64-linux-gnu.2.31 -O3 -Wall -Wextra -Werror "$lab/inspect.c" -o inspect
clang -O3 -Wall -Wextra -Werror -dynamiclib "$lab/receiver.c" -o receiver.dylib \
    -framework CoreMedia -framework CoreVideo -framework CoreFoundation -framework VideoToolbox
