#!/usr/bin/env python3
"""Verify ordered replay output and score original NV12 samples, never RGB previews."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import subprocess
import sys

import numpy as np

import nvt
from scenes import frames, SIZE, W, H, N, FPS, STAGES

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from compare import edge_mask, export_png, require

PICKS = (0, 59, 90, 150, 210, 299)


def quality(raw, got, width=W, height=H):
    src = np.frombuffer(raw, np.uint8).reshape(-1, width).astype(np.int16)
    err = np.abs(src - np.frombuffer(got, np.uint8).reshape(-1, width))
    edges = edge_mask(src[:height])
    sq = np.square(err, dtype=np.int32)
    return Counter(y=int(sq[:height].sum()), uv=int(sq[height:].sum()), edges=int(np.count_nonzero(edges)),
                   errors=int(np.count_nonzero(edges & (err[:height] >= 5))),
                   different=int(np.count_nonzero(err)))


def score(values, n, width=W, height=H):
    def psnr(sse, count):
        return round(10*math.log10(255**2*count/sse), 4) if sse else None
    pixels = n*width*height
    return dict(y_db=psnr(values['y'], pixels), uv_db=psnr(values['uv'], pixels//2),
                edge_pct=(round(100*values['errors']/values['edges'], 4) if values['edges'] else None),
                changed_samples=values['different'])


def describe(path, codec):
    name = "h264" if codec == "264" else "hevc"
    stream, = json.loads(subprocess.check_output(
        ["ffprobe", "-v", "error", "-f", name, "-show_entries", "stream=profile,width,height,has_b_frames",
         "-of", "json", str(path)]))['streams']
    require((stream["width"], stream["height"], stream["has_b_frames"]) == (W, H, 0),
            "Expected full-resolution video without B-frames")
    return name, stream["profile"]


def analyze(path, base, lib, previews=None, odd=False):
    stages = ("odd",) if odd else STAGES
    record, = [json.loads(s[7:]) for s in path.with_suffix('.log').read_text().splitlines()
               if s.startswith("RESULT ")]
    codec = record['codec']
    tiles = codec == 'nvt'
    sizes, micros = zip(*record["records"])
    require(len(sizes) == N*len(stages) and sum(sizes) == path.stat().st_size
            and sum(s > 0 for s in sizes) == record['written'], "Size/count mismatch")
    stats = [Counter() for _ in stages]
    copies, sent, exact = 0, 0, 0
    dec = proc = got = None
    if tiles:
        profile = "NV12"
        dec = nvt.Receiver(lib, W, H, int(path.stem[1:]))
        stream = path.open('rb')
    else:
        name, profile = describe(path, codec)
        proc = subprocess.Popen(["ffmpeg", "-v", "error", "-nostdin", "-xerror", "-err_detect", "explode",
                                 "-f", name, "-i", str(path), "-fps_mode", "passthrough",
                                 "-pix_fmt", "nv12", "-f", "rawvideo", "-"], stdout=subprocess.PIPE)
        stream = proc.stdout
    try:
        for i, raw in frames(base, odd=odd):
            if tiles:
                if sizes[i]:
                    msg = nvt.read_exact(stream, sizes[i])
                    pts, got = dec.decode(msg)
                    require(pts == round(i*1e6/FPS), "Unexpected tile timestamp")
                    _, key, _, count, moved, *_ = nvt.inspect(msg)
                    require(bool(key) == (i == 0), "Unexpected key")
                    if i:
                        sent += count
                        copies += moved
                require(raw == got, f"Frame {i} did not reconstruct exactly")
            else:
                require(sizes[i], "Missing video frame")
                got = nvt.read_exact(stream, SIZE)
            exact += raw == got
            if not tiles or path.stem == 'd32':
                stats[i//N].update(quality(raw, got))
            if previews and i in PICKS and path.stem in ('d32', 'v264-20000', 'v265-20000'):
                export_png(got, previews / f"{path.stem}-{i}.png", W, H, "bt709")
        require(not stream.read(1), "Unexpected trailing frame or data")
        if proc:
            require(not proc.wait(), "FFmpeg failed")
    finally:
        stream.close()
        if dec:
            dec.close()
        if proc and proc.poll() is None:
            proc.kill()
            proc.wait()

    def section(lo, hi):
        a, b = lo*N, hi*N
        section_sizes = sizes[a:b]
        vals = sum(stats[lo:hi], Counter())
        return dict(n=b-a, packets=sum(n > 0 for n in section_sizes),
                    bytes=sum(section_sizes), largest=max(section_sizes),
                    median_ms=round(float(np.median(micros[a:b]))/1000, 3),
                    p95_ms=round(float(np.percentile(micros[a:b], 95))/1000, 3),
                    **score(vals, b-a))

    return dict(codec=codec, profile=profile, reconstructed_exactly=exact, first=sizes[0],
                copies=copies, changed_tiles=sent, elapsed=round(record['seconds'], 4),
                total=section(0, len(stages)), sizes=sizes,
                stages={stage: section(j,j+1) for j,stage in enumerate(stages)})


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("base", type=Path)
    p.add_argument("folder", type=Path)
    p.add_argument("--lib", type=Path, default=HERE/"build/tiles.dylib")
    p.add_argument("--odd", action="store_true")
    p.add_argument("--previews", type=Path)
    a = p.parse_args()
    lib = nvt.library(a.lib)
    base = a.base.read_bytes()
    if a.previews:
        a.previews.mkdir(mode=0o700)
    out = {}
    tags = ["d32", "v264-20000", "v265-20000"]
    if not a.odd:
        tags += ["d16", "d64", "v264-10000", "v265-10000"]
    for tag in tags:
        result = analyze(a.folder / (tag+".es"), base, lib, a.previews, a.odd)
        print(tag, result['total'], flush=True)
        out[tag] = result
    with (a.folder/"metrics.json").open("x") as f:
        json.dump(dict(width=W, height=H, fps=FPS, n=N, stages=['odd'] if a.odd else STAGES, variants=out), f, indent=2)


if __name__ == "__main__":
    main()
