"""Device side. Writes only NVT packets or Annex B access units on stdout."""
import argparse
import contextlib
import ctypes as c
import hashlib
import json
from pathlib import Path
import sys
import time

import nvt
from scenes import SIZE, frames


class Video:
    def __init__(self, w, h, fmt, kbps, gop):
        self.size = w*h*3//2
        c.CDLL("librockchip_mpp.so.1", mode=c.RTLD_GLOBAL)
        self.lib = c.CDLL(str(Path(__file__).with_name("venc.so").resolve()))
        ptr, num, size = c.c_void_p, c.c_int, c.c_size_t
        self.lib.ve_create.argtypes = [num]*5
        self.lib.ve_create.restype = ptr
        self.lib.ve_frame.argtypes = [ptr, ptr, size, ptr, size, num]
        self.lib.ve_frame.restype = num
        self.lib.ve_free.argtypes = [ptr]
        self.lib.ve_free.restype = None
        self.buf = c.create_string_buffer(8 << 20)
        self.ctx = self.lib.ve_create(w, h, fmt, kbps, gop)
        nvt.check(self.ctx, "Cannot start MPP")

    def encode(self, frame, pts, key=False):
        n = self.lib.ve_frame(self.ctx, frame, len(frame), self.buf, len(self.buf), int(key))
        nvt.check(0 < n <= len(self.buf), "MPP returned no complete access unit")
        return self.buf[:n]

    def close(self):
        if self.ctx:
            self.lib.ve_free(self.ctx)
            self.ctx = None


def live(seconds, sink):
    import ustreamer
    import capture
    with (capture.temporary_sink() if not sink else contextlib.nullcontext(sink)) as name:
        start = time.monotonic()
        with ustreamer.Memsink(name, wait_timeout=.25) as reader:
            while time.monotonic() < start+seconds:
                f = reader.wait_frame()
                if not capture.valid(f, b"NV12", start):
                    continue
                w, h, stride = f["width"], f["height"], f["stride"]
                raw = f["data"]
                nvt.check(w <= stride and len(raw) == stride*h*3//2, "Bad NV12 stride")
                if w != stride:
                    raw = b"".join(raw[i:i+w] for i in range(0,len(raw),stride))
                yield w, h, int((f["grab_end_ts"]-start)*1e6), raw


def replay(limit, odd):
    import scenes
    base = nvt.read_exact(sys.stdin.buffer, SIZE)
    for i, data in frames(base, limit, odd):
        yield scenes.W, scenes.H, round(i*1e6/scenes.FPS), data


def matched(args):
    """First stream live NVT, then collect an exact short Direct comparison in RAM."""
    import capture
    import ustreamer
    import struct

    sink = args.existing_raw
    out = sys.stdout.buffer
    lib = nvt.library(Path(__file__).with_name("tiles.so"))
    enc = None
    live_count = 0
    with (capture.temporary_sink() if not sink else contextlib.nullcontext(sink)) as name:
        start = time.monotonic()
        try:
            for w, h, pts, frame in live(min(args.seconds, 10), name):
                if enc is None or (w, h, args.tile) != enc.geometry:
                    if enc:
                        enc.close()
                    enc = nvt.Sender(lib, w, h, args.tile)
                msg = enc.encode(frame, pts)
                live_count += 1
                if msg:
                    out.write(struct.pack("<I", len(msg)) + msg)
                    out.flush()
        finally:
            if enc:
                enc.close()
        elapsed = time.monotonic() - start
        out.write(bytes(4))
        out.flush()
        nvt.check(live_count, "No frames from the raw sink")
        state = capture.video_state()
        count = min(16, (60 << 20)//(w*h*3//2))
        try:
            packets, samples = capture.capture(ustreamer.Memsink, name, count, match_all=True)
        except RuntimeError as e:
            if "No exact pair" not in str(e):
                raise
            packets, samples = capture.capture(ustreamer.Memsink, name, 4, match_all=True)

    # The ordinary service is back before the HEVC pass begins.
    w, h = packets[0]["width"], packets[0]["height"]
    rate = state.get("h264", {}).get("bitrate", args.kbps)
    gop = state.get("h264", {}).get("gop", args.gop)
    info = dict(packets=[capture.meta(p) for p in packets], kbps=rate, gop=gop,
                live_count=live_count, elapsed=elapsed, state=state)
    out.write(json.dumps(info, allow_nan=False).encode() + b"\n")
    video = Video(w, h, 265, rate, gop)
    try:
        with nvt.Sender(lib, w, h, args.tile) as enc:
            for i, p in enumerate(packets):
                f = samples[i]
                stride, data = f["stride"], f["data"]
                nvt.check(w <= stride and len(data) == stride*h*3//2, "Bad stride")
                if w != stride:
                    data = b"".join(data[j:j+w] for j in range(0, len(data), stride))
                pts = round((p["grab_end_ts"] - packets[0]["grab_end_ts"]) * 1e6)
                msg = enc.encode(data, pts)
                hevc = video.encode(data, pts, p["key"])
                out.write(struct.pack("<II", len(msg), len(hevc)))
                out.write(hashlib.sha256(data).digest())
                out.write(msg)
                out.write(p["data"])
                out.write(hevc)
                out.flush()
    finally:
        video.close()


def main(args):
    if args.codec == "match":
        nvt.check(args.live, "Match requires a live sink")
        return matched(args)
    src = live(args.seconds, args.existing_raw) if args.live else replay(args.limit, args.odd)
    enc, geometry = None, None
    records = []
    written = 0
    t0 = time.monotonic()
    try:
        for w, h, pts, frame in src:
            if geometry != (w,h):
                if enc:
                    enc.close()
                geometry = (w,h)
                if args.codec == "nvt":
                    lib = nvt.library(Path(__file__).with_name("tiles.so"))
                    enc = nvt.Sender(lib,w,h,args.tile)
                else:
                    enc = Video(w,h,int(args.codec),args.kbps,args.gop)
            t = time.perf_counter_ns()
            payload = enc.encode(frame, pts)
            us = (time.perf_counter_ns()-t)//1000
            if payload:
                sys.stdout.buffer.write(payload)
                sys.stdout.buffer.flush()
                written += 1
            if not args.live:
                records.append([len(payload), us])
    finally:
        src.close()
        if enc:
            enc.close()
    nvt.check(written, "No video available")
    print("RESULT "+json.dumps(dict(codec=args.codec, records=records, written=written,
                                     seconds=time.monotonic()-t0)), file=sys.stderr)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("codec", choices=["nvt","264","265","match"])
    p.add_argument("--live", action="store_true")
    p.add_argument("--existing-raw")
    p.add_argument("--seconds", type=int, choices=range(1,601), default=15, metavar="1..600")
    p.add_argument("--odd", action="store_true")
    p.add_argument("--limit", type=int)
    p.add_argument("--tile", type=int, choices=(16,32,64), default=32)
    p.add_argument("--kbps", type=int, default=20000)
    p.add_argument("--gop", type=int, default=0)
    main(p.parse_args())
