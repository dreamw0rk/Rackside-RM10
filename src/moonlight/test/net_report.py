"""Measure frame pacing on the Mac. Both traces use local monotonic microseconds."""

import argparse
import json
import math
from pathlib import Path
from statistics import median

from live_report import numbers


def summary(values):
    v = sorted(values)
    if not v:
        raise ValueError("No measurements")
    return dict(
        p50=round(median(v) / 1000, 3),
        p95=v[math.ceil(0.95 * len(v)) - 1] / 1000,
        p99=v[math.ceil(0.99 * len(v)) - 1] / 1000,
        maximum=v[-1] / 1000,
    )


def packet_times(path):
    rows = path.read_text().splitlines()
    if not rows or rows.pop() != "done":
        raise ValueError("Missing kernel timestamps or truncated sample")
    first = {}
    dispatch = []
    for line in rows:
        fid, stamp, user = map(int, line.split())
        if stamp <= 0 or user < stamp:
            raise ValueError("Invalid socket timestamp")
        first[fid] = min(first.get(fid, stamp), stamp)
        dispatch.append(user - stamp)
    return first, dispatch


def score(rows, first, start, stop):
    if len(rows) < 2 or start < 0 or stop <= start or stop > rows[-1][1] - rows[0][1]:
        raise ValueError("Outside measured interval")
    source = [r for r in rows if start <= r[1] - rows[0][1] < stop]
    if len(source) < 2:
        raise ValueError("Too few frames")
    app = []
    net = []
    decode = []
    pauses = []
    both = 0
    prev = None
    for row in source:
        fid, received, begin, done, _, _ = row
        stamp = first.get(fid)
        if stamp is None or not 0 < stamp <= received <= begin <= done:
            raise ValueError("Unaligned timestamps")
        if prev is not None:
            old, kernel, callback = prev
            if fid <= old or done < callback:
                raise ValueError("Invalid frame order")
            app.append(done - callback)
            net.append(stamp - kernel)
            if app[-1] > 40000:
                pauses.append(done)
                both += int(net[-1] > 40000)
        decode.append(done - begin)
        prev = fid, stamp, done
    return dict(
        seconds=(stop - start) / 1e6,
        decoded=len(source),
        missing_ids=source[-1][0] - source[0][0] + 1 - len(source),
        fps=round((len(source) - 1) * 1e6 / (source[-1][3] - source[0][3]), 3),
        first_packet_gap_ms=summary(net),
        decode_gap_ms=summary(app),
        decoder_ms=summary(decode),
        pauses_over_40ms=len(pauses),
        also_over_40ms_at_kernel=both,
        pause_interval_ms=summary([b - a for a, b in zip(pauses, pauses[1:])])
        if len(pauses) > 1
        else None,
    )


def report(folder, label):
    first, dispatch = packet_times(folder / (label + ".dat"))
    rows = list(numbers(folder / "build" / (label + "-0-live.client"), 6, True))
    if len(rows) < 2:
        raise ValueError("Incomplete client log")
    return dict(
        decoded=len(rows),
        kernel_to_user_ms=summary(dispatch),
        after_startup=score(rows, first, 1500000, rows[-1][1] - rows[0][1] - 500000),
        matched=score(rows, first, 8000000, 22000000),
    )


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("labels", nargs="+")
    args = p.parse_args()
    print(json.dumps({k: report(args.folder, k) for k in args.labels}, indent=2))
