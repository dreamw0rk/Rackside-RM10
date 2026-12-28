# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare identical input in one decoder, one surface and one process.

Only the temporary test copy has an atomic switch. A and B share RNReserve;
the switch gates only the three RNCatchUp120 branches in Video.m. All app
sources and settings are left untouched. Exclude eight frames at each end.
"""

import argparse
import json
import os
import statistics
import subprocess as sp
from collections import defaultdict
from pathlib import Path


def instrument(root):
    native = Path(__file__).resolve().parents[1]
    video = (native / "Video.m").read_text()
    bench = (native / "tests/Burst120.m").read_text()
    assert video.count("if (_catchUp)") == 2
    assert video.count("if (self->_catchUp && drawable)") == 1
    video = "extern _Bool testBurstOn(void);\n" + video.replace(
        "if (_catchUp)", "if (_catchUp && testBurstOn())"
    ).replace(
        "if (self->_catchUp && drawable)",
        "if (self->_catchUp && testBurstOn() && drawable)",
    )
    (root / "SplitVideo.m").write_text(video)
    assert bench.count("stamp('I',n,base+elapsed,0);") == 1
    bench = bench.replace(
        "static os_unfair_lock guard=",
        """static atomic_bool testBurst;
bool testBurstOn(void) {return atomic_load_explicit(&testBurst,memory_order_relaxed);}
static os_unfair_lock guard=""",
    ).replace(
        "stamp('I',n,base+elapsed,0);",
        """unsigned sectionIndex=(n-1)/120;
        unsigned phase=sectionIndex ? (sectionIndex-1)%8 : 0;
        bool on=phase==1 || phase==2 || phase==4 || phase==7;
        atomic_store_explicit(&testBurst,on,memory_order_relaxed);
        stamp('I',n,base+elapsed,on);""",
    )
    (root / "SplitBench.m").write_text(bench)
    adapters = native / "../../research/rm10-612/dual422"
    cmd = [
        "clang",
        "-O3",
        "-arch",
        "arm64",
        "-fobjc-arc",
        "-fblocks",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wno-unused-function",
        "-Wno-unused-parameter",
        "-I",
        native,
        "-I",
        Path(os.environ["ML_CLIENT"]) / "src",
        "-I",
        adapters,
        "-I",
        adapters / "enhanced",
        root / "SplitBench.m",
        root / "SplitVideo.m",
        native / "Chroma444.m",
    ]
    for f in (
        "Cocoa",
        "VideoToolbox",
        "CoreVideo",
        "CoreMedia",
        "Metal",
        "MetalFX",
        "QuartzCore",
    ):
        cmd += ["-framework", f]
    sp.run([*cmd, "-o", root / "Split"], check=True)
    timing = root / "paired.us"
    timing.write_text("8333\n" * (120 + 64 * 120 + 12))
    with (root / "paired.events").open("w") as out:
        sp.run(
            [root / "Split", "catch", root / "scene.rnb", timing],
            stdout=out,
            check=True,
            timeout=125,
        )


def compare(path):
    clock = defaultdict(dict)
    states = {}
    for row in path.read_text().splitlines():
        key, n, t, value = row.split()
        clock[key][int(n)] = int(t)
        if key == "I":
            states[int(n)] = int(value)
    assert len(states) == 7812
    blocks = []
    for i in range(64):
        start = 121 + i * 120
        ids = range(start + 8, start + 112)
        assert len({states[n] for n in ids}) == 1
        assert all(n in clock["D"] for n in ids)
        rec = {
            "enabled": states[start],
            "received": len(ids),
            "gpu": sum(n in clock["G"] for n in ids),
            "waits": sum(n in clock["b"] for n in ids),
        }
        for key in ("RD", "Aa", "RG", "aG"):
            a, b = key
            rec[key] = statistics.median(
                clock[b][n] - clock[a][n]
                for n in ids
                if n in clock[a] and n in clock[b]
            )
        rec["interval_error_p95"] = sorted(
            abs(clock["R"][n] - clock["R"][n - 1] - 8333) for n in ids
        )[98]
        blocks.append(rec)
    out = {}
    for state in (0, 1):
        selected = [b for b in blocks if b["enabled"] == state]
        assert len(selected) == 32
        out["catch" if state else "reserve"] = {
            **{
                name: sum(x[name] for x in selected)
                for name in ("received", "gpu", "waits")
            },
            **{
                name: statistics.median(x[name] for x in selected)
                for name in ("RD", "Aa", "RG", "aG", "interval_error_p95")
            },
        }
    diff = {}
    for key in ("RD", "Aa", "RG", "aG"):
        values = []
        for i in range(0, len(blocks), 2):
            a, b = sorted(blocks[i : i + 2], key=lambda k: k["enabled"])
            assert a["enabled"] == 0 and b["enabled"] == 1
            values.append(b[key] - a[key])
        diff[key] = {
            "median": statistics.median(values),
            "min": min(values),
            "max": max(values),
        }
    return {
        "unit": "us",
        "mode": "steady 120 Hz, ABBA BAAB x8 in one instance, 8 samples excluded at both ends of every one-second block",
        "results": out,
        "paired_block_difference": diff,
        "blocks": blocks,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("root", type=Path)
    parser.add_argument("--replay-only", action="store_true")
    options = parser.parse_args()
    if not options.replay_only:
        instrument(options.root.resolve())
    print(json.dumps(compare(options.root / "paired.events"), indent=2))
