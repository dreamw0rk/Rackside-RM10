"""Pair RM10 RKCIF, hardware, RTP and Moonlight RM10 Metal timestamps."""

import argparse
import bisect
import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from native_stats import describe, numbers, offset, read_probe, udp_times, verify


def analyze(root, label, seconds=20):
    verify(re.fullmatch(r"[a-z]+23", label) and seconds > 0, "Bad trial")
    clocks = [json.loads(v) for v in (root / "clock.txt").read_text().splitlines()]
    verify(clocks and clocks == sorted(clocks), "Clock order")
    hw, live = {}, {}
    t, u, _, _ = read_probe(root / (label + ".rows"), 23, hw, live=live)
    frames = {v[0] // 1000: k for k, v in t.items()}
    sent = list(numbers(root / (label + ".socket"), 5))
    final = udp_times(sent, numbers(root / (label + ".tail"), 5))
    ids = {fid: sof for fid, sof, _, _, _ in sent}
    verify(
        len(frames) == len(t) and list(ids.values()) == sorted(set(ids.values())),
        "Bad SOF",
    )
    verify(
        all(sof in frames and frames[sof] in u for sof in ids.values()),
        "Unknown RTP frame",
    )
    lo = min(frames) + 2_000_000
    hi = lo + seconds * 1_000_000
    verify(max(frames) >= hi, "Short capture")
    keep = [n for sof, n in frames.items() if lo <= sof < hi]
    window = {n for n, sof in ids.items() if lo <= sof < hi}
    verify(window <= final.keys(), "Missing UDP tail")
    rows = {p: {} for p in "RDQGP"}
    changes, blocks = [], {}
    for line in (root / "build" / (label + "-0-live.metal")).read_text().splitlines():
        phase, *fields = line.split()
        n, stamp, value = map(int, fields)
        if phase == "B":
            verify(0 <= value <= 1620 and n not in blocks, "Tile count")
            blocks[n] = value
        if phase == "S":
            verify(value in (0, 1), "Unknown switch")
            changes.append((stamp, value))
        if phase in rows:
            verify(n in ids, "Unknown client frame")
            if phase in "RD":
                verify(n not in rows[phase], "Duplicate frame")
            rows[phase].setdefault(n, (stamp, value))
    verify(changes and changes == sorted(changes), "Bad switch order")
    result = dict(
        seconds=seconds,
        capture=len(keep),
        capture_gaps=keep[-1] - keep[0] + 1 - len(keep),
        sent=len(window),
        failed_udp=sum(s[4] for s in sent if s[0] in window),
        earlier_than_frame_end=sum(hw[n][0] < t[n][4] for n in keep),
        last_udp_ms=describe([final[n] for n in window]),
    )
    rtts = []
    for phase, data in rows.items():
        samples = sorted(
            (stamp, n, val) for n, (stamp, val) in data.items() if n in window
        )
        if not samples and phase == "P":
            result[phase] = None
            continue
        verify(len(samples) > 1, "Missing phase " + phase)
        latency, enhanced, gaps = [], [], []
        for j, (stamp, n, val) in enumerate(samples):
            k = bisect.bisect_right(clocks, [stamp, float("inf")])
            verify(
                0 < k < len(clocks) and clocks[k][0] - clocks[k - 1][0] < 15e6,
                "Clock gap",
            )
            rtts.append(max(clocks[k][2], clocks[k - 1][2]))
            delay = stamp + offset(clocks, stamp) - ids[n]
            verify(delay > 0, "Inconsistent clocks")
            latency.append(delay)
            if j:
                gaps.append(stamp - samples[j - 1][0])
            if phase != "R" and val & 1:
                enhanced.append(delay)
        result[phase] = dict(
            count=len(samples),
            fps=round(len(samples) / seconds, 3),
            cadence_fps=round((len(samples) - 1) * 1e6 / sum(gaps), 3),
            latency_ms=describe(latency),
            intervals_ms=describe(gaps),
            enhanced=len(enhanced),
            enhanced_ms=describe(enhanced),
            enhanced_pct=round(100 * len(enhanced) / len(samples), 2),
        )
    if blocks:
        gpu = rows["G"]
        ids_gpu = window.intersection(gpu)
        verify(all(n in blocks for n in ids_gpu), "Tile association")
        used = [blocks[n] if gpu[n][1] else 0 for n in ids_gpu]
        result["area_pct"] = round(100 * sum(used) / (1620 * len(used)), 3)
        result["full_frames"] = used.count(1620)
    result["clock_rtt_ms"] = describe(rtts)
    for start, finish in (("R", "D"), ("R", "G"), ("G", "P")):
        values = [
            rows[finish][n][0] - rows[start][n][0]
            for n in window.intersection(rows[finish], rows[start])
        ]
        result[start + "_to_" + finish + "_ms"] = describe(values)
    result["segments"] = []
    # Pair by switch state at submission, then retain only the fixed source
    # window. This avoids treating an adaptive frame with no residual as OFF.
    for active in (0, 1):
        subset = []
        for n in window.intersection(rows["G"], rows["P"], rows["R"], rows["Q"]):
            q = rows["Q"][n][0]
            if changes[bisect.bisect_right(changes, (q, 2)) - 1][1] == active:
                subset.append(n)
        if subset:
            result["window_on" if active else "window_off"] = dict(
                frames=len(subset),
                enhanced=sum(rows["P"][n][1] for n in subset),
                gpu_local_ms=describe(
                    [rows["G"][n][0] - rows["R"][n][0] for n in subset]
                ),
                presentation_ms=describe(
                    [
                        rows["P"][n][0] + offset(clocks, rows["P"][n][0]) - ids[n]
                        for n in subset
                    ]
                ),
            )
    if result["P"]:
        result["P"]["coverage_pct"] = round(
            100 * result["P"]["count"] / result["G"]["count"], 2
        )
        if result["P"]["count"] != result["G"]["count"]:
            result["P"]["fps"] = result["P"]["cadence_fps"] = None

    for j, (start, active) in enumerate(changes):
        end = changes[j + 1][0] if j + 1 < len(changes) else float("inf")
        # Group GPU completions by the switch at command submission, including warmup.
        shown = sorted(
            (stamp, n, val)
            for n, (stamp, val) in rows["G"].items()
            if start <= rows["Q"][n][0] < end
        )
        verify(shown, "No GPU work in segment")
        first = next(((s - start) / 1000 for s, _, v in shown if v == active), None)
        presented = sorted(
            (rows["P"][n][0], val) for _, n, val in shown if n in rows["P"]
        )
        display = next(((t - start) / 1000 for t, v in presented if v == active), None)
        result["segments"].append(
            dict(
                enabled=active,
                count=len(shown),
                presentations=len(presented),
                first_matching_presented_ms=display,
                enhanced=sum(v for _, _, v in shown),
                first_matching_ms=first,
            )
        )
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("labels", nargs="+")
    parser.add_argument("--seconds", type=int, default=20)
    args = parser.parse_args()
    print(
        json.dumps(
            {name: analyze(args.root, name, args.seconds) for name in args.labels},
            indent=2,
        )
    )
