#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
: "${OUT:?Set OUT to the output of the Mac build}"
src="$OUT/core-source"
ssl="${OPENSSL_ROOT_DIR:-$(brew --prefix openssl@3)}"
clang -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined -DHAS_SOCKLEN_T \
    -isystem "$src/src" -isystem "$src/enet/include" -isystem "$ssl/include" \
    tests/DecodeQueue.c "$OUT/quiet/libmoonlight-common-c.a" "$OUT/quiet/enet/libenet.a" \
    "$ssl/lib/libcrypto.a" -framework Security -framework CoreFoundation -o "${CHECK_QUEUE_OUT:-$OUT/QueueCheck}"
"${CHECK_QUEUE_OUT:-$OUT/QueueCheck}"
