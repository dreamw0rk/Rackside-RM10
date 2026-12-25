#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/.."
export OUT="${OUT:-$HOME/Library/Caches/local.mindw0rk.Prizma/build}"
mkdir -p "$OUT"
ml="${ML_CLIENT:-$OUT/moonlight-common-c}"
opus="${OPUS_ROOT_DIR:-$(brew --prefix opus)}"
clang -fobjc-arc -Wall -Werror -O2 -I. tests/lens.m -framework Cocoa -framework Metal -o "$OUT/LensCheck"
"$OUT/LensCheck"
clang -g -O1 -fsanitize=address,undefined -I"$ml/src" -I"$opus/include" tests/audio.c "$opus/lib/libopus.a" -framework AudioToolbox -o "$OUT/AudioCheck"
"$OUT/AudioCheck"
clang -I. -fobjc-arc -O2 -fblocks -Wall -Werror tests/RateCheck.m Rate.m -framework Foundation -o "$OUT/PresetCheck"
"$OUT/PresetCheck"
