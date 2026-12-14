"""Private pipe from uStreamer DHY2 to the authenticated protocol server."""

import os
import struct
import sys
import time
from pathlib import Path


def frames():
    # uStreamer can be restarted independently on a video mode change.
    while True:
        try:
            Path("hdmi.lease").touch()
            yield from read_sink()
        except (FileNotFoundError, OSError):
            time.sleep(0.12)


def read_sink():
    import ustreamer

    lease = Path("hdmi.lease")
    request = True
    serial = None
    last = time.monotonic()
    with ustreamer.Memsink("kvmd::hybrid2::raw", wait_timeout=0.12) as sink:
        while True:
            lease.touch()
            try:
                if os.read(0, 4096):
                    request = True
            except BlockingIOError:
                pass
            f = sink.wait_frame(key_required=request)
            if not f or not f["online"]:
                if time.monotonic() - last > 2:
                    return
                continue
            last = time.monotonic()
            data = f["data"]
            if (
                len(data) < 7
                or data[5] != 72
                or f["width"] != 1920
                or f["height"] != 1080
            ):
                continue
            seq, dma = struct.unpack_from("<IB", data)
            if time.monotonic() - f["encode_end_ts"] > 0.060 or (
                not f["key"] and (serial is None or seq != (serial + 1) & 0xFFFFFFFF)
            ):
                request = True
                continue
            serial = seq
            if request and not f["key"]:
                continue
            request = False
            yield data[6:], int(f["encode_begin_ts"] * 1e6), f["key"], dma


if __name__ == "__main__":
    os.set_blocking(0, False)
    if os.environ.get("RM10_SOURCE") == "pattern":
        sys.path.insert(0, str(Path.cwd()))
        import pattern

        source = pattern.video(False)
    else:
        source = frames()
    try:
        for i, (au, stamp, key, dma) in enumerate(source):
            sys.stdout.buffer.write(struct.pack("<IQB", len(au), stamp, key))
            sys.stdout.buffer.write(au)
            sys.stdout.buffer.flush()
            if i % 120 == 0:
                print("source frames=%d dma=%d" % (i + 1, dma), file=sys.stderr)
    finally:
        if os.environ.get("RM10_SOURCE") != "pattern":
            Path("hdmi.lease").unlink(missing_ok=True)
