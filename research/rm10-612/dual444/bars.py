"""Validate one synthetic dma-bars access unit from stdin. Never read HDMI."""

import argparse
import subprocess
import sys


def validate(frame, order):
    width, height = 1920, 1080
    pixels = width * height
    if len(frame) != pixels * 3 // 2:
        raise ValueError("Expected one 1080p 8-bit planar 4:2:0 frame")
    expected = [
        (16, 128, 128),
        (235, 127, 128),
        (62, 102, 239),
        (172, 41, 26),
        (31, 239, 118),
        (126, 127, 128),
    ]
    if order == "bgr":
        expected[2], expected[4] = expected[4], expected[2]
    result = []
    for x, target in zip(range(160, width, 320), expected):
        uv = pixels + width * (height // 4) // 2 + x // 2
        sample = [frame[i] for i in (width * (height // 2) + x, uv, uv + pixels // 4)]
        if max(abs(a - b) for a, b in zip(sample, target)) > 5:
            raise ValueError(
                f"Unexpected levels at x={x}, got {sample}, expected {target}"
            )
        result.append(sample)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("order", choices=("rgb", "bgr"))
    args = parser.parse_args()
    data = sys.stdin.buffer.read(4_000_001)
    if not 100 <= len(data) <= 4_000_000:
        raise ValueError("Bad fixture length")
    cmd = [
        "ffmpeg",
        "-nostdin",
        "-v",
        "error",
        "-xerror",
        "-f",
        "hevc",
        "-i",
        "pipe:0",
        "-frames:v",
        "1",
        "-pix_fmt",
        "yuv420p",
        "-f",
        "rawvideo",
        "pipe:1",
    ]
    frame = subprocess.check_output(cmd, input=data, timeout=8)
    print("bytes", len(data), "samples", validate(frame, args.order))
    print("order", args.order)
