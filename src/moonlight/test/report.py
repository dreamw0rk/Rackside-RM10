import json
import statistics as st
from collections import defaultdict
from pathlib import Path


def desc(xs):
    s = sorted(xs)
    if not s:
        return None
    return [round(st.median(xs), 2), round(s[int(len(s) * 0.95)], 2)]


def process(f, pool=None, indices=None, trace=None):
    C = [r.split() for r in f.read_text().splitlines()]
    D = [r.split() for r in f.with_suffix(".server").read_text().splitlines()]
    before, after = json.loads(f.with_suffix(".clock").read_text())

    def clock(g):
        return st.median(s[2] for s in g), st.median(s[1] for s in g)

    t1, x = clock(before)
    t2, y = clock(after)

    def shift(time):
        return time + x + (y - x) * (time - t1) / (t2 - t1)

    units = defaultdict(list)
    for seq, start, end, kind, n, mark in D:
        units[mark].append((int(start), int(end), int(seq), int(n)))
    left = int(D[0][1]) + 3_000_000
    right = min(int(D[-1][1]), shift(int(C[-1][3]))) - 200_000
    total = (right - left) / 1e6
    assert total > 1
    window = [r for r in D if left <= int(r[1]) < right]
    frames = [r for r in C if left <= shift(int(r[3])) < right]
    # Slice probes log the full encoded length before Moonlight strips
    # parameter sets from IDRs. Use it to retain recovered IDR frames.
    stages = None
    if f.with_suffix(".parts").exists() and f.stem.endswith("-ml"):
        stages = [
            int(line.split()[0])
            for line in f.with_suffix(".ingress").read_text().splitlines()
        ]
    matches = []
    client_order = {r[0]: i for i, r in enumerate(C)} if indices is not None else {}
    bad = 0
    for j, recv, decode, done, host, n, mark in frames:
        recv, decode, done = map(int, (recv, decode, done))
        if f.stem.endswith(("-hy", "-ws")):
            # Ordered WebSocket. The receiver numbers every message, including
            # NV12, from zero. Retain long stalls and verify length and suffix.
            index = int(j)
            if not 0 <= index < len(D):
                raise ValueError("Client frame outside source log")
            seq, start, end, kind, length, suffix = D[index]
            if (kind, length, suffix) != ("H", n, mark):
                raise ValueError(f"WebSocket frame mismatch at {j}")
            ok = [(int(start), int(end), int(seq), int(length))]
        elif stages is not None:
            number = int(j)
            sz = stages[number - 1] if 0 < number <= len(stages) else None
            ok = [
                k
                for k in units[mark]
                if k[3] == sz and -5000 <= shift(recv) - k[1] <= 2_000_000
            ]
        else:
            ok = [
                k
                for k in units[mark]
                if abs(k[3] - int(n)) <= 16 and -5000 <= shift(recv) - k[1] <= 400000
            ]
        if len(ok) != 1:
            bad += 1
            continue
        start, end, seq, length = ok[0]
        if indices is not None:
            if seq in indices:
                raise ValueError("Duplicate sequence")
            indices[seq] = client_order[j]
        matches.append(
            (
                (end - start) / 1e3,
                (shift(recv) - end) / 1e3,
                (done - recv) / 1e3,
                (shift(done) - start) / 1e3,
                seq,
            )
        )
    elapsed = [(int(b[3]) - int(a[3])) / 1e3 for a, b in zip(frames, frames[1:])]
    # A stalled frame may never reach the decoder. Track the worst source
    # call independently of matched-frame latency and decoder cadence.
    slowest = max(window, key=lambda r: int(r[2]) - int(r[1]))
    if trace is not None:
        # Two independent time series on the same host clock. No frame bytes.
        trace["encoded_ms"] = [round((int(r[2]) - left) / 1000, 3) for r in window]
        trace["decoded_ms"] = [
            round((shift(int(r[3])) - left) / 1000, 3) for r in frames
        ]
    if pool is not None:
        pool["seconds"] += total
        pool["matches"].extend(matches)
        pool["decoded"] += len(frames)
        pool["sizes"] += sum(int(i[4]) for i in window)
        pool["gaps"].extend(elapsed)
    return dict(
        name=f.stem,
        seconds=round(total, 3),
        source_fps=round(len(window) / total, 2),
        decoded_fps=round(len(frames) / total, 2),
        decoded_frames=len(frames),
        matched=len(matches),
        unique_indices=len(set(r[4] for r in matches)),
        nv12=sum(r[3] == "N" for r in window),
        video_mbps=round(sum(int(r[4]) for r in window) * 8 / total / 1e6, 2),
        clock_min_rtt_ms=[g[0][0] / 1000 for g in [before, after]],
        offset_change_ms=round((y - x) / 1e3, 3),
        source_max_gap_ms=round(
            max(int(b[2]) - int(a[2]) for a, b in zip(window, window[1:])) / 1e3, 2
        ),
        source_slowest_index=int(slowest[0]),
        source_slowest_ms=(int(slowest[2]) - int(slowest[1])) / 1000,
        decoded_max_gap_ms=max(elapsed, default=None),
        interval_ms=desc(elapsed),
        gaps_over_25ms=sum(t > 25 for t in elapsed),
        **{
            name: desc([r[i] for r in matches])
            for i, name in enumerate(
                ["encode_ms", "delivery_ms", "decode_ms", "total_ms"]
            )
        },
    )


def summary(files):
    totals = {}
    runs = []
    for f in files:
        mode = f.stem.split("-")[-1]
        pool = totals.setdefault(
            mode, dict(seconds=0, matches=[], sizes=0, decoded=0, gaps=[])
        )
        run = process(f, pool)
        if (
            run["matched"] != run["unique_indices"]
            or run["matched"] != run["decoded_frames"]
            or run["nv12"]
        ):
            raise ValueError(f"Unmatched or non-HEVC frames in {f}")
        runs.append(run)
    results = {}
    for mode, p in totals.items():
        n = p["decoded"]
        t = p["seconds"]
        results[mode] = dict(
            frames=n,
            seconds=round(t, 4),
            decoded_fps=round(n / t, 3),
            payload_mbps=round(p["sizes"] * 8 / t / 1e6, 3),
            gap_over_25_ms_pct=round(
                100 * sum(x > 25 for x in p["gaps"]) / len(p["gaps"]), 2
            ),
            gap_ms=desc(p["gaps"]),
            gap_p99_ms=round(sorted(p["gaps"])[int(len(p["gaps"]) * 0.99)], 2),
            gap_max_ms=round(max(p["gaps"]), 2),
            gaps_over_100ms=sum(t > 100 for t in p["gaps"]),
            gap_below_5_ms_pct=round(
                100 * sum(t < 5 for t in p["gaps"]) / len(p["gaps"]), 2
            ),
            **{
                key: desc([r[i] for r in p["matches"]])
                for i, key in enumerate(
                    ["encode_ms", "delivery_ms", "decode_ms", "total_ms"]
                )
            },
        )
    return dict(pooled=results, runs=runs)


def live(f):
    data = [r.split() for r in f.read_text().splitlines()]
    if any(r[-1] != "-" for r in data):
        raise ValueError("Expected no video samples")
    duration = (int(data[-1][3]) - int(data[0][3])) / 1e6
    return dict(
        frames=len(data),
        first_to_last_s=round(duration, 4),
        fps_after_first=round((len(data) - 1) / duration, 2),
        decode_ms=desc([(int(r[3]) - int(r[2])) / 1000 for r in data]),
        host_processing_ms=desc([float(r[4]) / 10 for r in data]),
    )


if __name__ == "__main__":
    import argparse

    parser = argparse.ArgumentParser()
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--live", type=Path, nargs="+")
    opts = parser.parse_args()
    raw = summary(opts.files)
    raw.update(
        statistics="[median, p95] in ms. No display or HID. Drop first 3s and last 0.2s of synthetic runs. Both streams run through a common Mac HEVC decoder. Browser rendering excluded.",
        format="Synthetic NV12 via DMA, MPP HEVC Main VBR. Size and target depend on the selected fixture.",
    )
    if opts.live:
        raw["live"] = [live(path) for path in opts.live]
    print(json.dumps(raw, indent=2))
