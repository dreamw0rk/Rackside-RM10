"""One shared raw reader and encoder for authenticated Direct Hybrid viewers."""
import asyncio
from concurrent.futures import ThreadPoolExecutor
import contextlib
import ctypes
import logging
from pathlib import Path
import time

from . import nvt
from .video import Video

SINK = "kvmd::hybrid::raw"
EXACT, HEVC, FAILED = b"N", b"H", b"!"
META = {"version": 1, "tile": 32, "hevc": "hev1.1.6.L123.B0", "kbps": 20000}
LOG = logging.getLogger(__name__)


class Encoder:
    """Never use a decoded HEVC picture as an NV12 predictor."""

    # Estimate motion from spatial coverage, not departure from the last key.
    # Sustained costly motion triggers HEVC. Quiescence restores an exact key.
    ENTER = 60   # changed samples per thousand
    HOLD = 30
    SETTLE = 0.22
    EXPENSIVE = 36 << 10
    FAST = 1/42

    def __init__(self, lib, w, h, video=Video):
        nvt.check(128 <= w <= 1920 and w % 16 == 0 and 128 <= h <= 1080 and h % 2 == 0,
                  "Hybrid needs even, 16-pixel aligned input up to 1080p")
        self.geometry = (w, h)
        self.tiles = nvt.Sender(lib, w, h, 32)
        self.video = video
        self.video_ctx = None
        self.last = None
        self.streak = 0
        self.moving_at = 0
        self.last_change = 0
        self.expensive = 0

    def close(self):
        if self.video_ctx:
            self.video_ctx.close()
            self.video_ctx = None
        self.tiles.close()
        self.last = None

    def encode(self, raw, now, request=False):
        w, h = self.geometry
        nvt.check(len(raw) == self.tiles.size, "Wrong NV12 size")
        pts = int(now*1_000_000)
        first = self.last is None
        same = not first and raw == self.last
        if same and not request and self.video_ctx is None:
            return None
        score = 0 if first or same else self.tiles.lib.nt_motion(raw, self.last, w, h)
        gap = now-self.last_change
        if not same:
            self.last = raw
            if score >= self.ENTER:
                self.streak = self.streak+1 if gap < self.SETTLE else 1
            else:
                self.streak = 0
            self.last_change = now

        key = first or request
        if self.video_ctx:
            if score >= self.HOLD:
                self.moving_at = now
            elif now-self.moving_at >= self.SETTLE:
                self.video_ctx.close()
                self.video_ctx = None
                self.streak = 0
                key = True
        elif not same and self.streak >= 2 and (self.expensive >= 2 or gap < self.FAST):
            # Keep cheap copies (scrolls and window drags) in exact mode at
            # desktop rates. Prefer MPP for high frame rates or expensive deltas.
            self.video_ctx = self.video(w, h, 265, META["kbps"], 0)
            self.moving_at = now
            key = True
            self.tiles.prev = None

        if self.video_ctx:
            if same and not key:
                return None
            return {"key": key, "data": HEVC + self.video_ctx.encode(raw, pts, key)}
        data = self.tiles.encode(raw, pts, key)
        if not data:
            return None
        self.expensive = (self.expensive+1 if not data[4] and self.streak and len(data) > self.EXPENSIVE else 0)
        return {"key": bool(data[4]), "data": EXACT + data}


def library():
    lib = nvt.library(Path(__file__).with_name("tiles.so"))
    lib.nt_motion.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
    lib.nt_motion.restype = ctypes.c_int
    return lib


class Reader:
    def __init__(self):
        self.encoder = self.sink = None
        self.lib = library()
        self.last_frame = time.monotonic()

    def close(self):
        if self.encoder:
            self.encoder.close()
            self.encoder = None
        if self.sink:
            self.sink.__exit__(None, None, None)
            self.sink = None

    def read(self, key):
        import ustreamer
        if not self.sink:
            try:
                self.sink = ustreamer.Memsink(SINK, wait_timeout=.12).__enter__()
            except FileNotFoundError:
                if time.monotonic()-self.last_frame > 4:
                    raise
                time.sleep(.08)
                return None
        frame = self.sink.wait_frame()
        now = time.monotonic()
        if not frame or not frame["online"]:
            if now-self.last_frame > 2:
                self.close()
                self.last_frame = now
            return None
        self.last_frame = now
        w, h, stride = frame["width"], frame["height"], frame["stride"]
        raw = frame["data"]
        nvt.check(frame["format"] == int.from_bytes(b"NV12", "little") and
                  w <= stride <= 8192 and len(raw) == stride*h*3//2, "Invalid raw format")
        if not self.encoder or self.encoder.geometry != (w,h):
            if self.encoder:
                self.encoder.close()
            self.encoder = Encoder(self.lib, w, h)
        if w != stride:
            raw = b"".join(raw[i:i+w] for i in range(0, len(raw), stride))
        return self.encoder.encode(raw, now, key)


class HybridSource:
    """Blocking memsink and MPP calls stay on one worker, including cleanup."""

    @contextlib.asynccontextmanager
    async def reading(self):
        loop = asyncio.get_running_loop()
        pool = ThreadPoolExecutor(max_workers=1, thread_name_prefix="hybrid")
        reader = Reader()
        failed = False

        async def read(key):
            nonlocal failed
            if failed:
                await asyncio.sleep(.5)
                return {"key": True, "data": FAILED}
            try:
                return await loop.run_in_executor(pool, reader.read, key)
            except Exception:
                failed = True
                LOG.exception("Direct Hybrid unavailable, returning to AVC")
                return {"key": True, "data": FAILED}

        try:
            yield read
        finally:
            try:
                await loop.run_in_executor(pool, reader.close)
            finally:
                pool.shutdown(wait=False)
