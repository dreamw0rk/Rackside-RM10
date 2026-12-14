"""Bridge native Hybrid messages into the authenticated KVMD media session."""
import asyncio
from concurrent.futures import ThreadPoolExecutor
import contextlib
import logging
import struct
import time

SINK = "kvmd::hybrid2::raw"
META = {"version": 2, "tile": 32, "hevc": "hev1.1.6.L153.B0", "kbps": 20000, "timing": 2}
LOG = logging.getLogger(__name__)
FMT = int.from_bytes(b"DHY2", "little")


def timing(frame):
    # Durations only. Browser and RM10 use independent monotonic clocks.
    a, b, c, d, dma = frame["timing"]
    def us(value):
        return max(0, min(round(value * 1e6), 65535))
    return struct.pack("<BB4H", frame["key"], dma, us(b-a), us(c-b), us(d-c), us(time.monotonic()-d))


class Reader:
    def __init__(self):
        self.sink = None
        self.last_frame = time.monotonic()
        self.serial = None
        self.asked = 0

    def close(self):
        if self.sink:
            self.sink.__exit__(None, None, None)
            self.sink = None
        self.serial = None
        self.asked = 0

    def accept(self, frame):
        data = frame["data"]
        if frame["format"] != FMT or len(data) < 5:
            raise ValueError("Unsupported capture format")
        serial, dma = struct.unpack_from("<IB", data)
        if len(data) == 5:
            if serial != self.serial:
                self.serial = None
            return None
        if data[5] not in b"NH":
            raise ValueError("Native encoder unavailable")
        if not frame["key"] and (self.serial is None or serial != (self.serial+1) & 0xffffffff):
            self.serial = None
            return None
        self.serial = serial
        if frame["key"]:
            self.asked = 0
        return {"key": bool(frame["key"]), "data": data[5:],
                "timing": (frame["grab_begin_ts"], frame["grab_end_ts"],
                           frame["encode_begin_ts"], frame["encode_end_ts"], dma)}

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
        now = time.monotonic()
        ask = (key or self.serial is None) and now >= self.asked
        frame = self.sink.wait_frame(key_required=ask)
        now = time.monotonic()
        if not frame or not frame["online"]:
            if now-self.last_frame > 2:
                self.close()
                self.last_frame = now
            return None
        self.last_frame = now
        if ask:
            self.asked = now+.25
        # The shared slot may still hold a key from before the viewer joined.
        # The request above schedules a new one even on a completely still desktop.
        if self.serial is None and now - frame["encode_end_ts"] > .060:
            return None
        return self.accept(frame)


class HybridSource:
    """Use one nonblocking-to-async bridge for all viewers."""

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
                return {"key": True, "data": b"!"}
            try:
                return await loop.run_in_executor(pool, reader.read, key)
            except Exception:
                failed = True
                LOG.exception("Direct Hybrid unavailable, returning to AVC")
                return {"key": True, "data": b"!"}

        try:
            yield read
        finally:
            try:
                await loop.run_in_executor(pool, reader.close)
            finally:
                pool.shutdown(wait=False)
