"""Replay adaptive HDMI timing trials using numeric logs only."""

import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from native_stats import analyze, describe, numbers, offset, verify


def run(root, label, seconds):
    summary = analyze(root, label, duration=seconds)
    files = root / "build" / (label + "-0-live.client")
    samples = [json.loads(s) for s in (root / "clock.txt").read_text().splitlines()]
    sof = {row[0]: row[1] for row in numbers(root / (label + ".socket"), 5)}
    first = (
        min(
            int(s.split()[2])
            for s in (root / (label + ".rows")).read_text().splitlines()
            if s.startswith("t ")
        )
        // 1000
        + 2_000_000
    )
    details = list(numbers(Path(str(files) + ".detail"), 6))
    clients = list(numbers(files, 6, True))
    verify(
        [r[0] for r in clients] == [r[0] for r in details], "Unmatched frame records"
    )
    accepted, rejected, updates, latency, work, durations = [], {}, 0, [], [], []
    for (fid, _, _, done, _, _), (_, gen, size, code, decode, join) in zip(
        clients, details
    ):
        if not first <= sof[fid] < first + seconds * 1_000_000:
            continue
        elapsed = done + offset(samples, done) - sof[fid]
        latency.append(elapsed)
        updates += int(size > 0)
        if code:
            rejected[str(code)] = rejected.get(str(code), 0) + 1
        elif gen:
            accepted.append(elapsed)
            work.append(join)
        if size:
            durations.append(decode)
    verify(
        len(latency) == summary["decoded"] and describe(latency) == summary["mac"],
        "Wrong time window",
    )
    return dict(
        summary,
        detail=dict(
            updates=updates,
            enhanced=len(accepted),
            rejected=rejected,
            base_only=len(latency) - len(accepted),
            enhanced_pct=round(100 * len(accepted) / len(latency), 2),
            enhanced_mac_ms=describe(accepted),
            compare_join_ms=describe(work),
            update_decode_ms=describe(durations),
        ),
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("directory", type=Path)
    p.add_argument("labels", nargs="+")
    p.add_argument("--seconds", type=int, default=21)
    args = p.parse_args()
    print(
        json.dumps(
            dict(
                window_s=[2, 2 + args.seconds],
                timings_ms=["median", "p95", "max"],
                runs={s: run(args.directory, s, args.seconds) for s in args.labels},
            ),
            indent=2,
        )
    )
