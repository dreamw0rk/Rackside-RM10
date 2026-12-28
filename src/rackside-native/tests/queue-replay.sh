#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Headless queue replay. Only inter-arrival delays in microseconds were
# recorded on the Mac. No video, addresses or packet payloads in the trace.
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/.."
: "${OUT:?Build Prizma first and set OUT to the build directory}"
d="$OUT/queue-replay"
mkdir -p "$d"
src="$OUT/core-source"
ssl="${OPENSSL_ROOT_DIR:-$(brew --prefix openssl@3)}"
adapters=../../research/rm10-612/dual422
cp "$OUT/Prizma.app/Contents/Resources/default.metallib" "$d/"
cp tests/queue-cluster.us "$d/cluster.us"
bash tests/decode-queue.sh
clang -arch arm64 -O3 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter \
  -DHAS_SOCKLEN_T -DRN_QUEUE_REPLAY -fobjc-arc -fblocks -I. -I"$adapters" -I"$adapters/enhanced" \
  -isystem "$src/src" -isystem "$src/enet/include" -isystem "$ssl/include" \
  tests/Burst120.m Video.m Chroma444.m "$OUT/quiet/libmoonlight-common-c.a" "$OUT/quiet/enet/libenet.a" \
  "$ssl/lib/libcrypto.a" -framework Security -framework Cocoa -framework VideoToolbox \
  -framework CoreVideo -framework CoreMedia -framework Metal -framework MetalFX -framework QuartzCore -o "$d/Replay"
python3 -IB - "$d" "${CHECK_QUEUE_OUT:-$OUT/QueueCheck}" <<'PY'
from pathlib import Path
import itertools
import subprocess
import sys

sys.path.insert(0, str(Path("tests").resolve()))
from burst120 import clip

d = Path(sys.argv[1])
gaps = list(map(int, (d / "cluster.us").read_text().split()))
assert len(gaps) == 460 and max(gaps) == 190567
events = "".join(f"{i} {t}\n" for i, t in enumerate(itertools.accumulate(gaps), 1))
for microseconds in [180, 300, 600, 1000, 1200]:
    result = subprocess.check_output(
        [sys.argv[2], "--timings", str(microseconds)],
        input=events + "0 0\n" + events, text=True, timeout=5,
    )
    assert "regular bound" in result and "catch bound" not in result, result
    print("service_us", microseconds, "refusals_regular", result.count("regular bound"), "refusals_catch 0")
clip(d / "scene.rnb")
(d / "regular.us").write_text("8333\n" * len(gaps))
PY
cd "$d"
for test in regular-reserve regular-catch cluster-reserve cluster-catch cluster-catch2 cluster-reserve2; do
    series="${test%-*}"
    mode="${test#*-}"
    ./Replay "${mode%2}" scene.rnb "$series.us" >"$test.events" 2>"$test.summary"
    echo "$test $(cat "$test.summary")"
done
