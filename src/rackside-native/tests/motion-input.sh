#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
: "${ML_CLIENT:?Set ML_CLIENT to the pinned moonlight-common-c checkout}"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
clang -I. -I"$ML_CLIENT/src" -fobjc-arc -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    tests/MotionInput.m KeyboardTools.m -framework Cocoa -framework QuartzCore -o "$tmp/input"
"$tmp/input"
