"""Audit RGB and ISP captures using only numeric Moonlight traces."""

import argparse
import bisect
import json
import re
import sys
from itertools import pairwise
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from native_stats import describe, numbers, offset, read_probe, udp_times, verify


def analyze(root, name, mode, seconds=10):
    verify(re.fullmatch("[a-z]+23", name) and seconds > 0, "Invalid window")
    tiles = 1620 if mode == "dvbm" else 1020
    clocks = [json.loads(x) for x in (root / "clock.txt").read_text().splitlines()]
    verify(clocks and clocks == sorted(clocks), "Clock order")
    sent = list(numbers(root / (name + ".socket"), 5))
    tails = list(numbers(root / (name + ".tail"), 5))
    final = udp_times(sent, tails)
    ids = {row[0]: row[1] for row in sent}
    stamps = list(ids.values())
    verify(stamps == sorted(set(stamps)), "Duplicate or out-of-order capture")
    lo = stamps[0] + 2_000_000
    hi = lo + seconds * 1_000_000
    verify(stamps[-1] >= hi, "Short transmission")
    keep = {fid for fid, stamp in ids.items() if lo <= stamp < hi}
    verify(keep and keep <= final.keys(), "Incomplete UDP timing")
    result = {
        "mode": mode,
        "seconds": seconds,
        "frames_sent": len(keep),
        "udp_errors": sum(f for i, _, _, _, f in sent + tails if i in keep),
        "last_udp_ms": describe([final[i] for i in keep]),
    }
    arrivals = list(numbers(root / (name + ".ingress"), 2))
    arrived = dict(arrivals)
    verify(
        len(arrivals) == len(arrived) and all(ids[n] in arrived for n in keep),
        "Missing or duplicate server timestamp",
    )
    ages = [arrived[ids[n]] - ids[n] for n in keep]
    verify(
        all(0 < arrived[ids[n]] - ids[n] <= final[n] for n in keep), "Server ordering"
    )
    result["server_ingress_ms"] = describe(ages)
    if mode == "dvbm":
        hw = {}
        t, u, _, _ = read_probe(root / (name + ".rows"), 23, hw)
        keys = {v[0] // 1000: n for n, v in t.items()}
        verify(all(keys.get(ts) in u for ts in stamps), "ISP frame missing")
        result["early"] = sum(hw[keys[ids[i]]][0] < t[keys[ids[i]]][4] for i in keep)
    phases = {k: {} for k in "RDBG"}
    for line in (root / "build" / (name + "-0-live.metal")).read_text().splitlines():
        k, *fields = line.split()
        n, stamp, value = map(int, fields)
        if k not in phases or n not in keep:
            continue
        if k == "B":
            verify(0 <= value <= tiles, "Invalid tile count")
        if k in "RDB":
            verify(n not in phases[k], "Repeated frame")
        phases[k].setdefault(n, (stamp, value))
    recv, gpu = phases["R"], phases["G"]
    verify(gpu.keys() <= phases["D"].keys() <= recv.keys(), "Frame mismatch")
    verify(
        all(recv[n][0] <= phases["D"][n][0] <= gpu[n][0] for n in gpu),
        "Client clock ordering",
    )
    net = []
    for k in "RDG":
        data = phases[k]
        delays = []
        times = sorted(ts for ts, _ in data.values())
        verify(len(times) > 1, "Missing " + k)
        for n, (ts, _) in data.items():
            j = bisect.bisect_right(clocks, [ts, float("inf")])
            verify(
                0 < j < len(clocks) and clocks[j][0] - clocks[j - 1][0] < 15e6,
                "No bracketing clock samples",
            )
            net.append(max(clocks[j][2], clocks[j - 1][2]))
            delay = ts + offset(clocks, ts) - ids[n]
            verify(delay > 0, "Clock mismatch")
            delays.append(delay)
        result[k] = {
            "count": len(data),
            "fps": len(data) / seconds,
            "latency_ms": describe(delays),
            "interval_ms": describe([b - a for a, b in pairwise(times)]),
        }
    result["clock_rtt_ms"] = describe(net)
    result["app_to_gpu_ms"] = describe([gpu[i][0] - recv[i][0] for i in gpu])
    result["received_hevc_mbps"] = round(
        sum(x[1] for x in recv.values()) * 8e-6 / seconds, 4
    )
    verify(gpu.keys() <= phases["B"].keys(), "Missing detail metadata")
    enabled = [n for n, (_, flag) in gpu.items() if flag & 1]
    result["enhanced"] = len(enabled)
    result["tile_pct"] = round(
        100 * sum(phases["B"][n][1] for n in enabled) / (len(gpu) * tiles), 3
    )
    result["full"] = sum(phases["B"][n][1] == tiles for n in enabled)
    if mode != "dvbm":
        raw = (root / (name + ".metrics")).read_text()
        stats = {k: int(v) for k, v in re.findall(r"(\w+)=([0-9]+)(?:\s|$)", raw)}
        verify(
            stats["sequence_gaps"] == stats["obscured"] == stats["rejected"] == 0,
            "Invalid HDMI capture",
        )
        if mode != "neon":
            verify(
                5 <= stats["slots"] <= 6 and stats["completed"] == stats["frames"],
                "Incomplete import or mismatched output",
            )
        if mode == "dma":
            verify(
                not enabled and not stats["extra"] and not stats["pack_us"],
                "Unexpected side stream",
            )
        else:
            verify(enabled and stats["updates"], "No decoded color layer")
        result["sender"] = stats
        result["sender_avg_au_bytes"] = round(stats["bytes"] / stats["frames"], 1)
        if (root / "cpu.txt").exists():
            samples = [row for row in numbers(root / "cpu.txt", 5) if lo <= row[1] < hi]
            verify(
                len(samples) > 10 and len({(r[0], r[2]) for r in samples}) == 1,
                "Sender CPU attribution",
            )
            first, last = samples[0], samples[-1]
            elapsed = last[1] - first[1]
            verify(elapsed >= 8e6, "Short CPU sample")
            used = sum(last[3:]) - sum(first[3:])
            result["sender_cpu_pct_one_core"] = round(
                used * 1e8 / (first[2] * elapsed), 1
            )
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("runs", nargs="+", help="label=mode")
    args = parser.parse_args()
    results = {}
    for spec in args.runs:
        label, mode = spec.split("=")
        verify(
            label not in results and mode in ("dvbm", "dma", "dma444", "neon"),
            "Bad run",
        )
        results[label] = analyze(args.root, label, mode)
    print(json.dumps(results, indent=2))
