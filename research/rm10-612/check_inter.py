"""Compare synthetic decoded NV12 planes with two independent MPP references."""

import argparse
import ctypes as ct
from contextlib import ExitStack
import json
from pathlib import Path
import struct
import subprocess
import tempfile

W, H, TOP = 2304, 1440, 448
FULL = W * H * 3 // 2


def fragment(f, eof=False):
    raw = f.read(4)
    if eof and not raw:
        return None
    if len(raw) != 4:
        raise ValueError("missing size")
    size = struct.unpack("<I", raw)[0]
    if not 0 < size <= FULL:
        raise ValueError("invalid AU size")
    data = f.read(size)
    if len(data) != size:
        raise ValueError("short AU")
    return data


def compare(path, join):
    dst = ct.create_string_buffer(FULL)
    with ExitStack() as stack:
        src = stack.enter_context(path.open("rb"))
        streams = [stack.enter_context(tempfile.TemporaryFile()) for _ in range(3)]
        total = 0
        count = 0
        while (a := fragment(src, True)) is not None:
            b = fragment(src)
            size = join(dst, FULL, a, len(a), b, len(b), count % 60)
            if not 0 < size <= FULL or count >= 128:
                raise ValueError(f"unsupported frame {count}")
            total += size
            count += 1
            for stream, unit in zip(streams, (a, b, dst[:size])):
                stream.write(unit)
        if not count:
            raise ValueError("empty fixture")
        procs = []
        try:
            for stream in streams:
                stream.seek(0)
                procs.append(
                    subprocess.Popen(
                        [
                            "ffmpeg",
                            "-nostdin",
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
                        stdin=stream,
                        stdout=subprocess.PIPE,
                    )
                )
            bad = []
            for i in range(count):
                planes = []
                for child, height in zip(procs, (TOP, H - TOP, H)):
                    n = height * W
                    y = child.stdout.read(n)
                    uv = child.stdout.read(n // 2)
                    if len(y) != n or len(uv) != n // 2:
                        raise ValueError("short decode")
                    planes.append((y, uv))
                if any(
                    top + bottom != combined for top, bottom, combined in zip(*planes)
                ):
                    bad.append(i)
            for child in procs:
                if child.stdout.read(1) or child.wait():
                    raise ValueError("unexpected decoder output")
        finally:
            for child in procs:
                if child.poll() is None:
                    child.kill()
                child.wait()
                child.stdout.close()
        return dict(
            frames=count,
            bytes_compared=FULL * count,
            mismatched_frames=len(bad),
            first_mismatch=bad[0] if bad else None,
            hevc_mbps_at_60=round(total * 8 * 60 / count / 1e6, 3),
        )


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--library", required=True, type=Path)
    p.add_argument("fixtures", nargs="+", type=Path)
    args = p.parse_args()
    join = ct.CDLL(str(args.library.resolve())).rm10_join
    join.argtypes = [
        ct.c_void_p,
        ct.c_size_t,
        ct.c_char_p,
        ct.c_size_t,
        ct.c_char_p,
        ct.c_size_t,
        ct.c_uint,
    ]
    join.restype = ct.c_int
    report = {str(f): compare(f, join) for f in args.fixtures}
    print(json.dumps(report, indent=2))
    return int(any(r["mismatched_frames"] for r in report.values()))


if __name__ == "__main__":
    raise SystemExit(main())
