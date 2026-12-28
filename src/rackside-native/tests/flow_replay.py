# SPDX-License-Identifier: GPL-3.0-or-later
"""Replay only frame numbers and relative microsecond timestamps. No video or network."""

import argparse
import gzip
import itertools
import json
import subprocess
from collections import defaultdict
from pathlib import Path


def extract(path):
    stamps = defaultdict(dict)
    for row in path.open():
        _, phase, number, time, detail = row.split()
        if phase in ("u", "q", "Y", "R", "D", "G", "P"):
            stamps[phase][int(number)] = (int(time), int(detail))
    t0 = min(t for t, _ in stamps["u"].values()) - 1000000
    assert t0 > 0

    def stamp(k, n):
        return stamps[k][n][0] - t0 if n in stamps[k] else 0

    for n in sorted(stamps["R"]):
        # The 0.33 trace has the first packet time as a difference. Derive
        # it from assembly + decoder queue. Compare with kernel timing separately.
        first = stamp("q", n) - stamps["q"][n][1] - stamps["Y"][n][1]
        socket_time, delay = stamps["u"][n]
        assert 0 <= delay < 0xFFFFFFFF
        yield (
            n,
            first,
            stamp("R", n),
            stamp("D", n),
            stamp("G", n),
            stamp("P", n),
            socket_time - t0 - delay,
        )


def verify(check, rows):
    lines = "".join(" ".join(map(str, row[:6])) + "\n" for row in rows)
    result = subprocess.run(
        [check.resolve(), "--replay"],
        input=lines,
        text=True,
        check=True,
        capture_output=True,
    )
    # Independent comparison including every frame that arrived but wasn't shown.
    expected = []
    previous = None
    for i, row in enumerate(rows):
        if not row[5]:
            continue
        if previous is not None:
            interval = row[5] - rows[previous][5]
            # Two display timestamps can match within the 1 μs conversion
            # error. As in the client, do not rewind the accepted timeline.
            if interval <= 0:
                continue
            if interval > 50000:
                group = rows[previous : i + 1]
                values = {}
                for field, col in (
                    ("input", 1),
                    ("ready", 2),
                    ("decoder", 3),
                    ("kernel", 6),
                ):
                    gaps = [b[col] - a[col] for a, b in itertools.pairwise(group)]
                    values[field] = max(gaps) if min(gaps) >= 0 else 0
                expected.append(
                    {
                        "frame": row[0],
                        "display": interval,
                        **values,
                        "after_gpu": max(0, row[5] - row[4]) if row[4] else 0,
                        "missing": row[0] - group[0][0] - (i - previous),
                    }
                )
        previous = i
    actual = [list(map(int, line.split())) for line in result.stdout.splitlines()]
    fields = ("frame", "display", "input", "ready", "decoder", "after_gpu", "missing")
    assert len(actual) == len(expected)
    for rec, sample in zip(actual, expected):
        assert rec == [sample[key] for key in fields], (rec, sample)
    return {
        "unit": "us",
        "received": len(rows),
        "shown": sum(r[5] > 0 for r in rows),
        "over_50ms": len(expected),
        "delivered_first_packet_gap_over_50ms": sum(
            e["input"] > 50000 for e in expected
        ),
        "kernel_gap_over_50ms_for_delivered_frames": sum(
            e["kernel"] > 50000 for e in expected
        ),
        "kernel_gap_over_33ms_for_delivered_frames": sum(
            e["kernel"] > 33000 for e in expected
        ),
        "missing_numbers": sum(b[0] - a[0] - 1 for a, b in itertools.pairwise(rows)),
        "events": expected,
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("check", type=Path)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--export", type=Path)
    args = parser.parse_args()
    if args.trace.suffix == ".gz":
        with gzip.open(args.trace, "rt") as source:
            rows = [tuple(map(int, line.split())) for line in source]
    else:
        rows = list(extract(args.trace))
    assert rows and all(len(row) == 7 and min(row) >= 0 for row in rows)
    if args.export:
        payload = "".join(" ".join(map(str, row)) + "\n" for row in rows)
        args.export.write_bytes(
            gzip.compress(payload.encode(), compresslevel=6, mtime=0)
        )
    print(json.dumps(verify(args.check, rows), indent=2))
