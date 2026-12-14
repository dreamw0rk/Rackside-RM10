"""Private pipe from uStreamer DHY2 to the authenticated protocol server."""

import os
import struct
import sys
import time
from pathlib import Path


SIZES = ((1920, 1080), (2560, 1440), (2304, 1440), (1920, 1200))


def publish_lease(path, kbps):
    if not 1000 <= kbps <= 60000:
        raise ValueError("invalid HEVC rate")
    import tempfile

    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as out:
        out.write(struct.pack("<I", kbps))
    os.replace(out.name, path)


def frames():
    publish_lease(Path("hdmi.lease"), int(os.environ.get("RM10_KBPS", "20000")))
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
    serial = size = None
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
            if data == b"\0\0\0\0\0!":
                if size is not None:
                    print("Hybrid capture reported encoder failure", file=sys.stderr)
                size, serial, request = None, None, True
                time.sleep(0.1)
                continue
            native = f["width"], f["height"]
            if native != size:
                size, serial, request = native, None, True
                print("Native HDMI %dx%d" % size, file=sys.stderr)
            if len(data) < 7 or data[5] != 72 or size not in SIZES:
                request = True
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
            yield (
                data[6:],
                int(f["encode_begin_ts"] * 1e6),
                int(f["key"]) | (SIZES.index(size) << 1),
                dma,
            )


if __name__ == "__main__":
    os.set_blocking(0, False)
    if os.environ.get("RM10_SOURCE") == "pattern":
        sys.path.insert(0, str(Path.cwd()))
        import pattern

        source = pattern.video(False)
    else:
        source = frames()
    # Local header flags: bit 0 IDR, bits 1-2 native mode (for pointer scaling).
    try:
        for i, (au, stamp, flags, dma) in enumerate(source):
            sys.stdout.buffer.write(struct.pack("<IQB", len(au), stamp, flags))
            sys.stdout.buffer.write(au)
            sys.stdout.buffer.flush()
            if i % 120 == 0:
                print("source frames=%d dma=%d" % (i + 1, dma), file=sys.stderr)
    finally:
        if os.environ.get("RM10_SOURCE") != "pattern":
            Path("hdmi.lease").unlink(missing_ok=True)
