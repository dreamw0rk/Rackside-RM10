# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a local, repeatable moving HEVC clip. Only FFmpeg generated pixels."""
from pathlib import Path
import argparse
import re
import struct
import subprocess as sp
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tests'))
from grid import grid


def encode(source, count):
    return sp.check_output([
        "ffmpeg", "-nostdin", "-loglevel", "error", "-f", "lavfi", "-i", source,
        "-frames:v", str(count), "-c:v", "hevc_videotoolbox", "-realtime", "1",
        "-bf", "0", "-g", str(count), "-b:v", "15M", "-bsf:v", "hevc_metadata=aud=insert",
        "-f", "hevc", "pipe:1"])


def generate(path):
    # 16:10, static edges and a moving center. The delayed auxiliary mask
    # exercises the same GPU comparison as an HDMI session.
    count = 180
    raw = encode("testsrc2=s=1536x1088:r=60000/1001,"
                 "pad=2304:1440:384:160:color=0x253349,drawgrid=w=128:h=64:t=1:c=white@0.12", count)
    aux = encode("nullsrc=s=2304x480:r=60000/1001,geq=lum=128:cb=128:cr=128", 1)
    headers, frames = {}, []
    prefix = b"\0\0\0\1"
    for nal in re.split(b"\0\0\0?\1", raw):
        if not nal:
            continue
        kind = (nal[0] >> 1) & 63
        if kind == 35:
            frames.append(bytearray())
        elif kind in (32, 33, 34):
            headers[kind] = prefix + nal
        elif kind < 32:
            frames[-1] += prefix + nal
    if len(frames) != count or len(headers) != 3 or not aux:
        raise ValueError("Invalid HEVC fixture")
    with path.open("wb") as out:
        out.write(struct.pack("<4sI", b"RNB1", count))
        for j, frame in enumerate(frames):
            key = 16 <= frame[4] >> 1 <= 23
            if j == 0 and not key:
                raise ValueError("IDR required")
            data = (b"".join(headers[k] for k in (32, 33, 34)) if key else b"") + frame
            data += grid(b"\xff"*202 + b"\x0f", aux if key or j < 3 else b"")
            data += bytes((-(len(data)+8)) % 1152)
            out.write(struct.pack("<II", len(data), key))
            out.write(data)


def intervals(path, output):
    # Export only relative microsecond deltas. Never package the original trace.
    stamps = []
    for line in path.read_text().splitlines():
        fields = line.split()
        if fields[:1] == ["RM10"]:
            fields = fields[1:]
        if fields[:1] == ["R"]:
            stamps.append(int(fields[2]))
    if len(stamps) < 600:
        raise ValueError("Short trace")
    gaps = [b - a for a, b in zip(stamps, stamps[1:])]
    if not all(0 <= x <= 250000 for x in gaps):
        raise ValueError("Unordered or incomplete trace")
    output.write_text("".join(f"{x}\n" for x in gaps))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path)
    parser.add_argument("--trace", type=Path)
    args = parser.parse_args()
    if args.trace:
        intervals(args.trace, args.target)
    else:
        generate(args.target)
