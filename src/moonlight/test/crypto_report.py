"""Compare encrypted Moonlight paths on matched generated animation frames."""

import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
import statistics

import compare_paths
import report


def parse_name(path):
    m = re.fullmatch(r"arm([1-9][0-9]*)(portable|armv8)-([1-9][0-9]*)-0-ml", path.stem)
    if not m:
        raise ValueError(
            f"Expected arm<index><portable|armv8>-<rate>-0-ml.client, got {path}"
        )
    return int(m[1]), m[2], int(m[3])


def compare(files):
    return compare_groups(files, parse_name, {"portable", "armv8"})


def compare_groups(files, label, variants):
    """Require one rate, unique run indices and the exact comparison groups."""
    labels = [label(f) for f in files]
    if len({r[2] for r in labels}) != 1 or len({r[0] for r in labels}) != len(files):
        raise ValueError("Use one target bitrate and unique trial numbers")
    groups = defaultdict(list)
    frames = {}
    order = []
    for (number, variant, _), path in sorted(zip(labels, files)):
        groups[variant].append(path)
        order.append(dict(trial=number, variant=variant))
    if set(groups) != variants:
        raise ValueError(f"Expected comparison groups {sorted(variants)}")
    result = dict(target_mbps=labels[0][2], order=order, groups={})
    for variant, paths in groups.items():
        raw = report.summary(paths)
        stats = result["groups"][variant] = raw["pooled"]["ml"]
        stats["runs"] = runs = raw["runs"]
        ingress = []
        remaining = []
        for run, f in zip(runs, paths):
            positions = {}
            pool = dict(seconds=0, matches=[], sizes=0, decoded=0, gaps=[])
            report.process(f, pool=pool, indices=positions)
            run.update(compare_paths.hardware(f, run["seconds"], positions))
            rows = compare_paths.ingress_rows(f, positions)
            ingress.extend(rows)
            # The sender handoff timestamp shares the original MPP start.
            # Includes sender queue, network and receiving stack, not VT decode.
            tail = [
                frame[0] + frame[1] - event[4] / 1000
                for frame, event in zip(pool["matches"], rows, strict=True)
            ]
            remaining.extend(tail)
            run["sender_to_receiver_ms"] = report.desc(tail)
            seq = {row[4]: row[3] for row in pool["matches"]}
            if list(seq) != list(positions):
                raise ValueError("Frame order mismatch")
            frames[f] = seq
        for column, key in ((2, "packetize_ms"), (4, "input_to_sender_ms")):
            stats[key] = report.desc([r[column] / 1000 for r in ingress])
        stats["sender_to_receiver_ms"] = report.desc(remaining)
        for key in ("board_cpu_pct", "eth0_tx_mbps"):
            stats[key] = round(statistics.mean(r[key] for r in runs), 3)
        stats["peak_c"] = max(r["peak_c"] for r in runs)
    common = sorted(set.intersection(*(set(v) for v in frames.values())))
    if not common:
        raise ValueError("No shared animation frames")
    result["common_frames_per_run"] = len(common)
    for variant, paths in groups.items():
        result["groups"][variant]["common_total_ms"] = report.desc(
            [frames[p][seq] for p in paths for seq in common]
        )
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("files", type=Path, nargs="+")
    p.add_argument("--out", type=Path, default=Path("build/armv8.json"))
    args = p.parse_args()
    data = compare(args.files)
    args.out.write_text(json.dumps(data, indent=2) + "\n")
    for key, d in data["groups"].items():
        print(key, {k: v for k, v in d.items() if k != "runs"})
