"""Score matched synthetic frames and isolate per-stage costs at a given rate."""

import argparse
from collections import defaultdict
import json
from pathlib import Path

import report


def ingress_rows(f, positions):
    ingress = [
        list(map(int, r.split()))
        for r in f.with_suffix(".ingress").read_text().splitlines()
    ]
    client = [r.split() for r in f.read_text().splitlines()]
    rows = []
    parts = f.with_suffix(".parts")
    lengths = (
        {
            int(r[0]): int(r[5])
            for r in (line.split() for line in parts.read_text().splitlines())
        }
        if parts.exists()
        else {}
    )
    for seq, k in positions.items():
        j = int(client[k][0]) - 1
        if (
            j < 0
            or j >= len(ingress)
            or (
                ingress[j][0] != lengths.get(seq)
                if lengths
                else abs(ingress[j][0] - int(client[k][5])) > 16
            )
        ):
            raise ValueError("Frame ID or length mismatch in packetizer stats")
        rows.append(ingress[j])
    return rows


def hardware(f, interval, positions):
    # In the common steady interval, compare eth0 and /proc/stat deltas.
    start = (
        int(f.with_suffix(".server").read_text().splitlines()[0].split()[1]) + 3000000
    )
    lines = [
        list(map(int, r.split()))
        for r in f.with_suffix(".board").read_text().splitlines()
    ]
    window = [r for r in lines if start <= r[1] < start + int(interval * 1e6)]
    if len(window) < 2:
        raise ValueError("Missing board telemetry")
    first, last = window[0], window[-1]
    active = 100 * (1 - (last[4] - first[4]) / (last[3] - first[3]))
    data = dict(
        board_cpu_pct=round(active, 2),
        eth0_tx_mbps=round((last[2] - first[2]) * 8 / (last[1] - first[1]), 3),
        peak_c=round(max(r[5] for r in window) / 1000, 2),
    )
    if f.stem.endswith("-ml"):
        rows = ingress_rows(f, positions)
        for i, name in enumerate(
            ("input_to_ingress_ms", "packetize_ms", "handoff_ms", "input_to_sender_ms"),
            1,
        ):
            data[name] = report.desc([r[i] / 1000 for r in rows])
    return data


def main():
    import numpy as np
    import rates

    p = argparse.ArgumentParser()
    p.add_argument("files", type=Path, nargs="+")
    p.add_argument("--out", type=Path, default=Path("build/paths.json"))
    args = p.parse_args()
    panel = np.fromfile("build/qhd.nv12", dtype=np.uint8).reshape(1170, 1200)
    groups = defaultdict(list)
    positions = {}
    traces = {}
    for f in args.files:
        _, rate, _, mode = f.stem.split("-")
        if f in positions or not rate.isdigit() or not 1 <= int(rate) <= 60:
            raise ValueError("Duplicate run or invalid target label")
        if mode not in ("ws", "hy", "ml") or not f.with_suffix(".hevc").is_file():
            raise ValueError("Expected synthetic 1440p files")
        report.process(
            f, indices=positions.setdefault(f, {}), trace=traces.setdefault(f, {})
        )
        groups[mode + rate].append(f)
    chosen = sorted(set.intersection(*(set(m) for m in positions.values())))
    if not chosen:
        raise ValueError("No common frame indices")
    print("Shared frames", len(chosen), flush=True)
    results = dict(quality_indices=chosen, groups={})
    for name, files in sorted(groups.items()):
        mode = files[0].stem.split("-")[-1]
        stats = report.summary(files)
        pooled = stats["pooled"][mode]
        output = results["groups"][name] = dict(**pooled, runs=stats["runs"])
        observations = []
        for f, run in zip(files, stats["runs"]):
            run.update(hardware(f, run["seconds"], positions[f]))
            run["trace"] = traces[f]
            print(
                f.stem,
                run["total_ms"],
                run.get("packetize_ms"),
                run["board_cpu_pct"],
                run["eth0_tx_mbps"],
                flush=True,
            )
            values = rates.samples(f, positions[f], chosen, panel, None)
            run["quality"] = rates.aggregate(values)
            observations.extend(values)
        output["quality"] = rates.aggregate(observations)
        for key in ("board_cpu_pct", "eth0_tx_mbps"):
            output[key] = round(sum(r[key] for r in stats["runs"]) / len(files), 3)
        output["source_max_gap_ms"] = max(r["source_max_gap_ms"] for r in stats["runs"])
        print(name, output["quality"], flush=True)
    args.out.write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()
