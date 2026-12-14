#!/usr/bin/env python3
"""Receive the short live check. Stdout contains numeric measurements only."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys

from bench import HERE, W, H, SIZE, score, quality
import compare
import nvt


def analyze(lib, stream):
    def read(n):
        return nvt.read_exact(stream, n)

    count = total = 0
    dec = None
    try:
        while True:
            size, = struct.unpack("<I", read(4))
            if not size:
                break
            nvt.check(size <= nvt.MAX_PACKET + nvt.HEADER.size, "Oversized live packet")
            packet = read(size)
            geometry, key, *_ = nvt.inspect(packet)
            if not dec or dec.geometry != geometry:
                nvt.check(key, "Missing live key")
                if dec:
                    dec.close()
                dec = nvt.Receiver(lib, *geometry)
            dec.decode(packet)
            total += size
            count += 1
    finally:
        if dec:
            dec.close()
    print(f"Live: {count} CRC-verified packets, {total} bytes", file=sys.stderr)
    meta = json.loads(stream.readline(1 << 18))
    packets = meta["packets"]
    n = len(packets)
    nvt.check(0 < n <= 16 and count > 0, "Invalid sample count")
    nvt.check(all((p["width"], p["height"]) == (W, H) and 0 < p["size"] <= 8 << 20
                  for p in packets), "This comparison expects 1080p")
    sources, avc, hevc, sizes = [], bytearray(), bytearray(), []
    dec = None
    try:
        for i, packet in enumerate(packets):
            ns, hs = struct.unpack("<II", read(8))
            nvt.check(ns <= nvt.MAX_PACKET + nvt.HEADER.size and 0 < hs <= 8 << 20,
                      "Invalid comparison lengths")
            digest = read(32)
            if ns:
                msg = read(ns)
                if not dec:
                    dec = nvt.Receiver(lib, *nvt.inspect(msg)[0])
                pts, raw = dec.decode(msg)
                nvt.check(pts == round((packet["grab_end_ts"] - packets[0]["grab_end_ts"])*1e6),
                          "Wrong source timestamp")
            nvt.check(dec and len(raw) == SIZE and hashlib.sha256(raw).digest() == digest,
                      f"Wrong NV12 reference at {i}")
            sources.append(raw)
            avc.extend(read(packet["size"]))
            hevc.extend(read(hs))
            sizes.append((ns, packet["size"], hs))
    finally:
        if dec:
            dec.close()
    nvt.check(not stream.read(1), "Unexpected trailing data")
    _, decoded = compare.decode(bytes(avc), packets, range(n))
    h265 = subprocess.check_output(
        ["ffmpeg", "-nostdin", "-v", "error", "-xerror", "-err_detect", "explode",
         "-f", "hevc", "-i", "pipe:0", "-fps_mode", "passthrough",
         "-pix_fmt", "nv12", "-f", "rawvideo", "-"], input=hevc)
    nvt.check(len(h265) == n*SIZE, "Wrong HEVC frame count")
    results = {}
    for j, name in enumerate(("nvt", "direct", "hevc")):
        stats = Counter()
        for i, raw in enumerate(sources):
            frame = (raw, decoded[i], h265[i*SIZE:(i+1)*SIZE])[j]
            stats.update(quality(raw, frame))
        lengths = [s[j] for s in sizes]
        results[name] = dict(bytes=sum(lengths), first=lengths[0], packets=sum(x > 0 for x in lengths),
                             **score(stats, n))
    return dict(width=W, height=H, frames=n, kbps=meta["kbps"], gop=meta["gop"],
                span_ms=round((packets[-1]["grab_end_ts"]-packets[0]["grab_end_ts"])*1000, 2),
                live=dict(frames=meta["live_count"], packets=count, bytes=total,
                          seconds=round(meta["elapsed"], 3)), variants=results)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lib", type=Path, default=HERE/"build/tiles.dylib")
    args = parser.parse_args()
    print(json.dumps(analyze(nvt.library(args.lib), sys.stdin.buffer), indent=2))
