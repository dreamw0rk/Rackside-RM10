#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Write the frozen 0.39 comparison library to a disposable test directory.
set -euo pipefail
dir=${1:?Specify a test directory}
if [[ -n "${PRIZMA_REFERENCE_METALLIB:-}" ]]; then
    cp "$PRIZMA_REFERENCE_METALLIB" "$dir/reference.metallib"
else
    xcrun -sdk macosx metal -O2 -c "$(dirname "$0")/fixtures/Video-0.39.metal" -o "$dir/reference.air"
    xcrun -sdk macosx metallib "$dir/reference.air" -o "$dir/reference.metallib"
fi
