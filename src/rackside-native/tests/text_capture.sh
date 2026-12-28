#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
out=${OUT:-"$HOME/Library/Caches/local.mindw0rk.Prizma/build"}
s=$(mktemp -d "$out/text.XXXXXXXX")
sed 's/NSPasteboard.generalPasteboard/fixture/g' TextCapture.m > "$s/TestCapture.inc"
if grep -q 'generalPasteboard' "$s/TestCapture.inc"; then exit 1; fi
clang -Wall -Werror -fobjc-arc -fblocks -I. -I"$s" tests/text_capture.m -framework Cocoa -framework CoreVideo -framework CoreImage -framework Vision -framework CoreText -framework QuartzCore -o "$s/Test"
cd "$s"
echo "Using $s"
./Test
