"""Decode a synthetic picture-fixture capture with FFmpeg and compare NV12 exactly."""

import struct
import sys
import subprocess


def read(f):
    (n,) = struct.unpack("<I", f.read(4))
    if not 0 < n <= 4976640:
        raise ValueError(n)
    b = f.read(n)
    if len(b) != n:
        raise ValueError("short AU")
    return b


def dec(au, h):
    samples = subprocess.check_output(
        [
            "ffmpeg",
            "-xerror",
            "-loglevel",
            "error",
            "-f",
            "hevc",
            "-i",
            "pipe:0",
            "-pix_fmt",
            "nv12",
            "-f",
            "rawvideo",
            "pipe:1",
        ],
        input=b"".join(au),
    )
    n = h * 2304 * 3 // 2
    if len(samples) != len(au) * n:
        raise ValueError("wrong frame count/size")
    return [samples[i : i + n] for i in range(0, len(samples), n)]


with open(sys.argv[1], "rb") as f:
    if f.readline() != b"crop 448 5 OK\n":
        raise ValueError("crop self-check")
    all_au = [[read(f) for _ in range(3)] for _ in range(20)]
    if f.read(1):
        raise ValueError("trailing data")
a, b, c = [dec(s, h) for s, h in zip(zip(*all_au), [448, 992, 1440])]
for i, (u, lower, pair) in enumerate(zip(a, b, c)):
    if (
        pair
        != u[: 448 * 2304] + lower[: 992 * 2304] + u[448 * 2304 :] + lower[992 * 2304 :]
    ):
        raise ValueError("mismatch", i)
print("exact NV12", len(c), len(c[0]) * len(c))
