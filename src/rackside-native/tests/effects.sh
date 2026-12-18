#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
clang -I. -fobjc-arc -O2 -fblocks -Wall -Werror tests/RateCheck.m Rate.m -framework Foundation -o "$tmp/rate"
"$tmp/rate"
clang -I. -fobjc-arc -O2 -Wall -Werror tests/Effects.m -framework Foundation -framework QuartzCore \
    -framework Metal -framework MetalFX -o "$tmp/effects"
"$tmp/effects"
