"""Bounded RM10 synthetic encoder test. Uses no HDMI, network or Moonlight sender."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import time

import pattern


def summary(rows, split):
    if not rows:
        raise ValueError("empty run")
    first, full = [], []
    for _, start, ready, end, prefix, size, sent in rows:
        if not (start <= ready <= end and 0 <= prefix < size and not sent):
            raise ValueError("invalid MPP event")
        if bool(prefix) != split:
            raise ValueError("missing or unexpected MPP slice")
        first.append((ready - start) / 1000)
        full.append((end - start) / 1000)

    def desc(seq):
        return [
            round(statistics.median(seq), 3),
            sorted(seq)[(95 * len(seq) - 1) // 100],
        ]

    return dict(
        frames=len(rows),
        first_ms=desc(first),
        full_ms=desc(full),
        early=sum(a < b for a, b in zip(first, full)),
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=("whole", "join"))
    parser.add_argument(
        "--frames", type=int, default=600, choices=range(60, 3601), metavar="N"
    )
    args = parser.parse_args()
    if Path("slice-mode").exists() or Path("ml.parts").exists():
        raise SystemExit("use a new, private directory")
    if Path("/proc/mpp_service/rkvenc0/sessions-info").read_text().strip():
        raise SystemExit("encoder busy")
    os.environ.update(RM10_FIXTURE_MODE="2", RM10_KBPS="60000")
    Path("slice-mode").write_text(args.mode)
    digest = hashlib.sha256()
    frames = pattern.video("ml", collect_board=False)
    t = time.monotonic()
    peak = 0
    try:
        for i in range(args.frames):
            if i % 30 == 0:
                temp = int(Path("/sys/class/thermal/thermal_zone0/temp").read_text())
                peak = max(peak, temp)
                if temp >= 80000 or time.monotonic() - t > 2 + args.frames / 30:
                    raise RuntimeError("temperature or duration guard")
            au, _, flags, dma = next(frames)
            if not dma or not au.startswith((b"\0\0\1", b"\0\0\0\1")) or flags & 0xC0:
                raise RuntimeError("expected a complete HEVC access unit and DMA")
            digest.update(au)
        elapsed = time.monotonic() - t
    finally:
        frames.close()
    rows = [
        list(map(int, line.split()))
        for line in Path("ml.parts").read_text().splitlines()
    ]
    if len(rows) != args.frames:
        raise RuntimeError("frame count")
    print(
        json.dumps(
            dict(
                kernel=os.uname().release,
                mode=args.mode,
                fps=round(len(rows) / elapsed, 2),
                peak_c=peak / 1000,
                bitstream_sha256=digest.hexdigest(),
                **summary(rows, args.mode == "join"),
            )
        )
    )


if __name__ == "__main__":
    main()
