"""Generate NV12 patch inputs or compare two length-prefixed synthetic HEVC fixtures."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/moonlight/test"))
from color_chart import expected


def compare(stream, full):
    results = {}
    for levels in ("limited", "full"):
        n = int.from_bytes(stream[:4], "little")
        if not 6 < n <= len(stream) - 4:
            raise ValueError("Truncated IDR")
        au, stream = stream[4:4+n], stream[4+n:]
        parts = re.split(b"\x00\x00\x00?\x01", au)
        vcl = [p for p in parts if p and (p[0] >> 1) & 63 < 32]
        if len(vcl) != 2 or any((p[0] >> 1) & 63 not in (19, 20) for p in vcl):
            raise ValueError("Expected exactly two IDR slices")
        meta = json.loads(subprocess.check_output([
            "ffprobe", "-v", "error", "-f", "hevc", "-show_entries",
            "stream=pix_fmt,color_space,color_range,width,height", "-of", "json", "-"
        ], input=au))["streams"][0]
        if (meta["width"], meta["height"]) != (2304,1440) or meta["color_range"] != ("pc" if full else "tv"):
            raise ValueError("Unexpected geometry or HEVC signalling")
        results[levels] = dict(vcl_sha256=[hashlib.sha256(s).hexdigest() for s in vcl],
                               signalling=meta)
    if stream:
        raise ValueError("Trailing data")
    return results


def verify(studio, full):
    a, b = compare(studio, False), compare(full, True)
    for levels in ("limited", "full"):
        if a[levels]["vcl_sha256"] != b[levels]["vcl_sha256"]:
            raise ValueError("The full-range flag changed the slices")
    if a["limited"]["vcl_sha256"] == a["full"]["vcl_sha256"]:
        raise ValueError("Both patterns produced identical slices")
    return dict(default=a, flagged=b)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", type=Path)
    args = parser.parse_args()
    if not args.files:
        if sys.stdout.isatty():
            parser.error("Redirect the binary patch values to a file")
        for full in (False, True):
            sys.stdout.buffer.write(expected("BT.709", full))
    elif len(args.files) == 2:
        print(json.dumps(verify(*(p.read_bytes() for p in args.files)), indent=2))
    else:
        parser.error("Supply default and flagged outputs together")
