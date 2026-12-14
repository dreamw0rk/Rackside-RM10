"""Score numeric, one-boot RM10 HDMI traces. No video or input is needed."""

import argparse
import bisect
import json
from pathlib import Path
import statistics


def describe(us):
    values = sorted(us)
    if not values:
        return None
    return [
        round(v / 1000, 3)
        for v in (
            statistics.median(values),
            values[int(0.95 * len(values))],
            values[-1],
        )
    ]


def offset(samples, ts):
    # Interpolate the median of the five quickest round trips in each batch.
    i = bisect.bisect_right(samples, [ts, float("inf")])
    if i == 0 or i == len(samples):
        return samples[0 if not i else -1][1]
    a, b = samples[i - 1], samples[i]
    return a[1] + (b[1] - a[1]) * (ts - a[0]) / (b[0] - a[0])


def numbers(path, columns, client=False):
    for line in path.read_text().splitlines():
        fields = line.split()
        if client:
            if not fields or fields.pop() != "-":
                raise ValueError("Not an HDMI timing log")
        if len(fields) != columns:
            raise ValueError("Malformed row")
        yield tuple(map(int, fields))


def analyze(root, label, window_seconds=None):
    clocks = [json.loads(t) for t in (root / "clock.txt").read_text().splitlines()]
    if len(clocks) < 2 or clocks != sorted(clocks):
        raise ValueError("Need ordered clock probes")
    sent = list(numbers(root / (label + ".socket"), 5))
    by_id = {s[0]: s for s in sent}
    if not sent or len(sent) != len(by_id):
        raise ValueError("Missing or duplicate socket records")
    client = list(numbers(root / "build" / (label + "-0-live.client"), 6, True))
    if not client or len({c[0] for c in client}) != len(client):
        raise ValueError("Missing or duplicate client records")
    first, last = sent[0][1], sent[-1][1]
    lo, hi = first + 3_000_000, last - 200_000
    if window_seconds is not None:
        stop = lo + window_seconds * 1_000_000
        if stop > hi:
            raise ValueError("Requested window exceeds steady session")
        hi = stop
    if hi - lo < 1_000_000:
        raise ValueError("Measurement too short")
    raw = list(numbers(root / (label + ".ve"), 9))
    ve = [r for r in raw if lo <= r[1] < hi]
    times = [r[1] for r in ve]
    for split, start, a, b, f, cb, eoi, joined, end in ve:
        if not (
            start <= a <= b <= joined <= end
            and start <= eoi <= joined
            and (
                (split and start <= f <= cb <= eoi) or (not split and not f and not cb)
            )
        ):
            raise ValueError("Invalid encoder timeline")
    received = {c[0] for c in client}
    packets = [s for s in sent if lo <= s[1] < hi]
    steady = [c for c in client if c[0] in by_id and lo <= by_id[c[0]][1] < hi]
    gaps = [b[3] - a[3] for a, b in zip(steady, steady[1:])]
    if not gaps or min(gaps) < 0 or times != sorted(times) or not ve:
        raise ValueError("Invalid clock or empty sample")
    delay = [c[3] + offset(clocks, c[3]) - by_id[c[0]][1] for c in steady]
    if min(delay) < 0:
        raise ValueError("Bad cross-clock match")
    # Match a socket's capture marker only to its immediately following
    # encoder call, never to a previous call or a different frame.
    leads = []
    for _, stamp, elapsed, split, _ in packets:
        i = bisect.bisect_left(times, stamp - 1)
        if split and i < len(times) and times[i] - stamp < 2000 and ve[i][0]:
            leads.append(ve[i][6] - stamp - elapsed)
    ticks = [
        list(map(int, line.split()[1:]))
        for line in (root / "watch.log").read_text().splitlines()
        if line.startswith("tick ")
    ]
    ticks = [r for r in ticks if lo <= r[0] < hi]
    if len(ticks) < 2:
        raise ValueError("Missing telemetry")
    dt = ticks[-1][0] - ticks[0][0]
    worst = max(ve, key=lambda x: x[8] - x[1])
    return dict(
        duration_s=round((last - first) / 1e6, 3),
        window_s=round((hi - lo) / 1e6, 3),
        decoded=len(client),
        sent=len(sent),
        all_partial=sum(s[3] for s in sent),
        duplicate_timestamps=len(sent) - len(set(s[1] for s in sent)),
        client_unmatched=len(received - by_id.keys()),
        measured=len(steady),
        mean_au_bytes=round(statistics.mean(c[5] for c in steady), 1),
        encoder_count=len(ve),
        hw_split=sum(r[0] for r in ve),
        measured_socket=len(packets),
        partial=sum(s[3] for s in packets),
        decoded_partial=sum(by_id[c[0]][3] for c in steady),
        partial_matched=len(leads),
        before_last=sum(t > 0 for t in leads),
        lead_ms=describe(leads),
        socket_ms=describe(s[2] for s in packets),
        fallback=sum(s[4] for s in packets),
        encoder_ms=describe(r[8] - r[1] for r in ve),
        first_ms=describe(r[4] - r[1] for r in ve if r[0]),
        callback_ms=describe(r[5] - r[4] for r in ve if r[0]),
        wait_tail_ms=describe(r[6] - r[5] for r in ve if r[0]),
        put_ms=describe(r[3] - r[2] for r in ve),
        join_ms=describe(r[7] - r[6] for r in ve),
        worst_call_us=[x - worst[1] if x else None for x in worst[2:]],
        mac_ms=describe(delay),
        decode_ms=describe(c[3] - c[1] for c in steady),
        gap_ms=describe(gaps),
        gaps_over_100ms=sum(g > 100000 for g in gaps),
        fps=round(len(steady) * 1e6 / (hi - lo), 2),
        eth0_mbps=round((ticks[-1][4] - ticks[0][4]) * 8 / dt, 2),
        peak_c=max(t[1] for t in ticks) / 1000,
        irq_s=round((ticks[-1][-1] - ticks[0][-1]) * 1e6 / dt, 2),
        max_irq_s=round(
            max(
                (b[-1] - a[-1]) * 1e6 / (b[0] - a[0]) for a, b in zip(ticks, ticks[1:])
            ),
            2,
        ),
        rtt_min_ms=describe(c[2] for c in clocks),
        clock_edge_s=round(
            max(0, clocks[0][0] - steady[0][3], steady[-1][3] - clocks[-1][0]) / 1e6, 3
        ),
    )


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("label")
    parser.add_argument("--root", type=Path, default=Path("."))
    parser.add_argument("--window-seconds", type=int, help="Limit the steady interval")
    args = parser.parse_args()
    print(json.dumps(analyze(args.root, args.label, args.window_seconds), indent=2))
