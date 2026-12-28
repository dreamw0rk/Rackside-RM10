#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Use only the private Mac input, queue and platform code. The transport
# sink is local to the test and cannot deliver events to a KVM.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${OUT:?Build the native Mac app first}"
src="$OUT/core-source"
ssl="${OPENSSL_ROOT_DIR:-$(brew --prefix openssl@3)}"
cmp MouseDelivery.h "$src/src/MouseDelivery.h"
d=$(mktemp -d "$OUT/delivery.XXXXXX")
trap 'rm -rf "$d"' EXIT
flags=(-O1 -g -fsanitize=address,undefined)
if [[ "${1:-}" == --bench ]]; then flags=(-O3);fi
clang -DHAS_SOCKLEN_T "${flags[@]}" -Wall -Wextra -Werror -Wno-unused-parameter \
 -isystem "$src/src" -isystem "$src/enet/include" -isystem "$ssl/include" tests/MouseDelivery.c \
 "$src/src/Platform.c" "$src/src/LinkedBlockingQueue.c" -ffunction-sections -Wl,-dead_strip \
 -framework CoreFoundation -o "$d/Timing"
if nm -u "$d/Timing" | grep -E '_(connect|socket|sendto|sendmsg|CGEventPost|sendInputPacketOnControlStream)$';then exit 1;fi
"$d/Timing" "$@"
