"""Read the one verified RGB3 frame from stdin. No image editor or color conversion."""

import binascii
import hashlib
import json
import struct
import sys
import zlib
from pathlib import Path

import chart


def chunk(name, data):
    return (
        struct.pack(">I", len(data))
        + name
        + data
        + struct.pack(">I", binascii.crc32(name + data) & 0xFFFFFFFF)
    )


def export(frame, digest, dest, save=True):
    if len(frame) != 1920 * 1080 * 3 or hashlib.sha256(frame).hexdigest() != digest:
        raise ValueError("transfer verification failed")
    report = chart.check(frame, True)
    aligned = chart.align(
        frame, report.get("row_shift", 0), report.get("reverse_triplets", False)
    )
    image = bytearray(len(frame))
    for j, k in enumerate(report["rgb_indices"]):
        image[j::3] = aligned[k::3]
    header = struct.pack(">IIBBBBB", 1920, 1080, 8, 2, 0, 0, 0)
    lines = b"".join(b"\0" + image[i : i + 5760] for i in range(0, len(image), 5760))
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(lines, 6))
        + chunk(b"IEND", b"")
    )
    report.update(
        sha256_rgb3=digest,
        sha256_png=hashlib.sha256(png).hexdigest(),
        width=1920,
        height=1080,
    )
    if save:
        (dest / "RM10-1080p60.rgb3").write_bytes(frame)
        (dest / "RM10-1080p60.png").write_bytes(png)
        (dest / "frame.json").write_text(json.dumps(report, indent=2) + "\n")
    return report


if __name__ == "__main__":
    print(
        export(
            sys.stdin.buffer.read(1920 * 1080 * 3 + 1), sys.argv[1], Path(sys.argv[2])
        )
    )
