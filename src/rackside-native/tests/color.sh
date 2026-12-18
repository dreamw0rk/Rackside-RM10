#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
clang -O2 -fobjc-arc -Wall -Wextra -Werror tests/DisplayColor.m -framework Cocoa -framework QuartzCore -o "$tmp/test"
"$tmp/test"
