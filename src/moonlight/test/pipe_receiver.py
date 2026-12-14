"""Measure private HEVC pipe delivery on RM10 without Moonlight or HDMI."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import statistics
import struct
import subprocess
import sys

import pattern

HEADER = struct.Struct("<IQB")
MAX_AU = 8 << 20
GEOMETRY = 2 << 1  # 2304x1440
KEY, PREFIX, TAIL = 1, 128, 64


def fingerprint(digest, au):
    digest.update(struct.pack("<I", len(au)))
    digest.update(au)


def send(count):
    os.environ.update(RM10_FIXTURE_MODE="2", RM10_KBPS="60000")
    digest = hashlib.sha256()
    frames = pattern.video(
        "ml", collect_board=False, after_send=lambda au: fingerprint(digest, au)
    )
    try:
        for _ in range(count):
            data, start, flags, dma = next(frames)
            if not dma:
                raise RuntimeError("DMA import failed")
            # The first slice was written from the MPP callback. This is
            # exactly the remaining write performed by source.py.
            sys.stdout.buffer.write(HEADER.pack(len(data), start, flags))
            sys.stdout.buffer.write(data)
            sys.stdout.buffer.flush()
    finally:
        frames.close()
    Path("sender.sha").write_text(digest.hexdigest())


def exact(pipe, size):
    data = pipe.read(size)
    if len(data) != size:
        raise EOFError("truncated HEVC pipe")
    return data


def receive(pipe):
    size, start, flags = HEADER.unpack(exact(pipe, HEADER.size))
    if (
        flags not in (GEOMETRY, GEOMETRY | KEY, GEOMETRY | PREFIX)
        or not 5 <= size <= MAX_AU
    ):
        raise ValueError("bad HEVC header")
    data = exact(pipe, size)
    first = end = pattern.now()
    prefix = 0
    if flags & PREFIX:
        other, stamp, kind = HEADER.unpack(exact(pipe, HEADER.size))
        if stamp != start or kind != GEOMETRY | TAIL or not 5 <= other <= MAX_AU - size:
            raise ValueError("bad HEVC continuation")
        prefix = size
        rest = exact(pipe, other)
        end = pattern.now()
        data += rest
    if not data.startswith((b"\0\0\1", b"\0\0\0\1")):
        raise ValueError("expected HEVC Annex B")
    return data, (start, first, end, prefix, len(data))


def describe(values):
    values = sorted(values)
    return [
        round(statistics.median(values) / 1000, 3),
        values[int(0.95 * len(values))] / 1000,
    ]


def analyze(mode, events, parts):
    split = mode != "whole"
    timings = []
    for event, row in zip(events, parts, strict=True):
        start, arrived, complete, prefix, size = event
        seq, src, first, eoi, n, length, sent = row
        if not (
            src == start <= first <= eoi <= complete
            and first <= arrived <= complete
            and prefix == sent
            and size == length
            and 0 <= n < length
            and bool(n) == split
            and sent in (0, n)
            and (mode == "early" or not sent)
            and (not timings or (seq > timings[-1][0] and src > timings[-1][1]))
        ):
            raise ValueError("inconsistent local HEVC frame")
        timings.append((seq, src, first, eoi, arrived, complete, sent))
    if not timings or (mode == "early" and not any(t[6] for t in timings)):
        raise ValueError("no frames in requested mode")
    lo, hi = timings[0][1] + 3_000_000, timings[-1][3] - 200_000
    measured = [t for t in timings if lo <= t[1] < hi]
    if hi <= lo or not measured:
        raise ValueError("insufficient steady state")
    return dict(
        mode=mode,
        verified=len(timings),
        measured=len(measured),
        seconds=round((hi - lo) / 1e6, 4),
        fps=round(len(measured) * 1e6 / (hi - lo), 2),
        partial=sum(bool(t[6]) for t in measured),
        before_eoi=sum(t[4] < t[3] for t in measured),
        mpp_first_ms=describe(t[2] - t[1] for t in measured),
        mpp_full_ms=describe(t[3] - t[1] for t in measured),
        first_received_ms=describe(t[4] - t[1] for t in measured),
        complete_ms=describe(t[5] - t[1] for t in measured),
        final_pipe_ms=describe(t[5] - t[3] for t in measured),
        lead_ms=describe(t[5] - t[4] for t in measured),
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("mode", choices=("whole", "join", "early"))
    parser.add_argument("--frames", type=int, required=True)
    parser.add_argument("--producer", action="store_true")
    args = parser.parse_args()
    if not 300 <= args.frames <= 3600:
        parser.error("pipe benchmark needs 300 to 3600 frames")
    if args.producer:
        return send(args.frames)
    if Path("/proc/mpp_service/rkvenc0/sessions-info").read_text().strip():
        raise SystemExit("encoder busy")
    with Path("slice-mode").open("x") as output:
        output.write(args.mode)
    digest = hashlib.sha256()
    events = []
    peak = 0
    with subprocess.Popen(
        [
            sys.executable,
            "-B",
            __file__,
            args.mode,
            "--producer",
            "--frames",
            str(args.frames),
        ],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
    ) as child:
        try:
            for i in range(args.frames):
                if i % 30 == 0:
                    peak = max(
                        peak,
                        int(Path("/sys/class/thermal/thermal_zone0/temp").read_text()),
                    )
                    if peak >= 80000:
                        raise RuntimeError("temperature guard")
                au, event = receive(child.stdout)
                events.append(event)
                fingerprint(digest, au)
            if child.stdout.read(1) or child.wait(timeout=4):
                raise RuntimeError("incomplete producer")
        finally:
            if child.poll() is None:
                child.kill()
    if digest.hexdigest() != Path("sender.sha").read_text():
        raise ValueError("reassembled HEVC digest mismatch")
    rows = [
        list(map(int, line.split()))
        for line in Path("ml.parts").read_text().splitlines()
    ]
    print(
        json.dumps(
            dict(
                kernel=os.uname().release,
                peak_c=peak / 1000,
                sha256=digest.hexdigest(),
                **analyze(args.mode, events, rows),
            )
        )
    )


if __name__ == "__main__":
    main()
