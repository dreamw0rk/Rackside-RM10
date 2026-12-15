"""Measure compression errors on the colored glyphs of panel.py in NV12."""

from pathlib import Path
import json
import re
import struct
import subprocess as sp
import sys
import numpy as np


def frames(data):
    pos = 0
    while pos < len(data):
        if len(data) - pos < 8:
            raise ValueError("truncated record header")
        n, us = struct.unpack_from("<II", data, pos)
        pos += 8
        if not (6 <= n <= 2304 * 1440 * 2 and pos + n <= len(data) and us):
            raise ValueError("invalid record")
        yield data[pos : pos + n], us
        pos += n


def run(name):
    path = Path(name)
    if path.stat().st_size > 96 * 1024 * 1024:
        raise ValueError("Oversize fixture")
    rec = list(frames(path.read_bytes()))
    if len(rec) != 120:
        raise ValueError("frame count")
    aus, t = zip(*rec)
    cmd = [
        "ffmpeg",
        "-hide_banner",
        "-loglevel",
        "info",
        "-f",
        "hevc",
        "-i",
        "pipe:0",
        "-c",
        "copy",
        "-bsf:v",
        "trace_headers",
        "-f",
        "null",
        "-",
    ]
    info = sp.run(cmd, input=aus[0], capture_output=True, check=True).stderr.decode()

    def field(key):
        m = re.search(r"\s" + key + r"\s+[01]+\s+=\s+(-?\d+)", info)
        return int(m[1]) if m else None

    meta = {
        k: field(k)
        for k in [
            "chroma_format_idc",
            "pps_cb_qp_offset",
            "pps_cr_qp_offset",
            "slice_qp_delta",
            "init_qp_minus26",
            "pps_beta_offset_div2",
            "pps_tc_offset_div2",
        ]
    }
    if meta["chroma_format_idc"] != 1:
        raise ValueError(meta)
    sizes = [len(a) for a in aus]
    panel = np.fromfile("panel.nv12", dtype=np.uint8).reshape(1170, 1200)
    yy = panel[:780, 448:744].astype(np.int16)
    uv = panel[780:, 448:744].astype(np.int16)
    mask = np.abs(uv - 128).reshape(390, 148, 2).max(axis=2) > 22
    chroma = mask.repeat(2, axis=1)
    if not mask.any():
        raise ValueError("Missing colored text")
    luma = chroma.repeat(2, axis=0)
    # Avoid re-scaling. Decode a fixed region spanning every position of the moving panel.
    cmd = [
        "ffmpeg",
        "-v",
        "error",
        "-xerror",
        "-threads",
        "4",
        "-f",
        "hevc",
        "-i",
        "pipe:0",
        "-vf",
        "crop=896:780:488:130",
        "-pix_fmt",
        "nv12",
        "-f",
        "rawvideo",
        "pipe:1",
    ]
    raw = sp.check_output(cmd, input=b"".join(aus))
    pics = np.frombuffer(raw, dtype=np.uint8).reshape(120, 1170, 896)
    errors = []
    for i, p in enumerate(pics):
        k = min(i, 89)
        left = 10 * min(k, 120 - k)
        p = p[:, left : left + 296]
        dy = np.roll(p[:780], k * 4, axis=0) - yy
        dc = np.roll(p[780:], k * 2, axis=0) - uv
        errors.append(
            [
                np.mean(np.square(v, dtype=np.float64))
                for v in [dy[luma], dc[chroma], dy, dc]
            ]
        )
    e = np.array(errors)

    def rms(q):
        return np.round(np.sqrt(q.mean(axis=0)), 4).tolist()

    out = dict(
        sps_pps=meta,
        coverage=int(mask.sum()),
        idr=rms(e[[0, 60]]),
        moving=rms(e[:90]),
        still=rms(e[100:]),
        all=rms(e),
        mbps=round(sum(sizes) * 8 / 2e6, 3),
        max_bytes=max(sizes),
        times_ms=np.round(np.percentile(t, [50, 95, 99, 100]) / 1000, 3).tolist(),
    )

    return out


if __name__ == "__main__":
    if len(sys.argv) < 2:
        raise SystemExit("Pass one or more synthetic fixtures")
    print(json.dumps({n: run(n) for n in sys.argv[1:]}, indent=2))
