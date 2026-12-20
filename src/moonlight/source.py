"""Private pipe from uStreamer DHY2 to the authenticated protocol server."""

import os
import socket
import struct
import sys
import time
from pathlib import Path


SIZES = ((1920, 1080), (2560, 1440), (2304, 1440), (1920, 1200), (3440, 1440))
LEASE_MAGIC = 0x524D3130


def publish_lease(path, kbps):
    if not 1000 <= kbps <= 60000:
        raise ValueError("invalid HEVC rate")
    import tempfile

    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as out:
        out.write(struct.pack("<IIQ", kbps, LEASE_MAGIC, time.monotonic_ns()))
    os.replace(out.name, path)


def refresh_lease(path):
    fd = os.open(path, os.O_RDWR | os.O_NOFOLLOW | os.O_NONBLOCK)
    try:
        st = os.fstat(fd)
        if os.stat_result(st).st_size == 16:
            os.pwrite(fd, struct.pack("<Q", time.monotonic_ns()), 8)
        else:
            os.utime(fd, None)
    finally:
        os.close(fd)


def frames():
    # Only the temporary test kernel supports partial VEPU511 polling.
    marker = Path("live-slices")
    if (
        os.uname().release != "6.12.69-rm10-slice1"
        or not marker.is_file()
        or marker.is_symlink()
    ):
        yield from leased_frames()
        return
    path = Path("hevc.sock")
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as peer:
        path.unlink(missing_ok=True)
        peer.bind(str(path))
        peer.settimeout(0.023)
        try:
            yield from leased_frames(peer)
        finally:
            path.unlink(missing_ok=True)


def leased_frames(peer=None):
    publish_lease(Path("hdmi.lease"), int(os.environ.get("RM10_KBPS", "20000")))
    # uStreamer can be restarted independently on a video mode change.
    while True:
        try:
            refresh_lease(Path("hdmi.lease"))
            yield from read_sink(peer)
        except (FileNotFoundError, OSError):
            time.sleep(0.12)


def read_sink(peer=None):
    import ustreamer

    lease = Path("hdmi.lease")
    request = True
    serial = size = None
    consumed_us = 0
    last = time.monotonic()
    with ustreamer.Memsink("kvmd::hybrid2::raw", wait_timeout=0.12) as sink:
        while True:
            refresh_lease(lease)
            try:
                if os.read(0, 4096):
                    request = True
            except BlockingIOError:
                pass
            prefix = None
            if peer is not None and not request and size == (2304, 1440):
                # A whole AU may have won the race with its wakeup. Skipping
                # that AU's queued datagram prevents a duplicate first block.
                # Count empty wakeups as well, and bound the entire drain.
                deadline = time.monotonic() + 0.023
                for _ in range(16):
                    left = deadline - time.monotonic()
                    if left <= 0:
                        break
                    peer.settimeout(left)
                    try:
                        packet = peer.recv(163848)
                    except TimeoutError:
                        break
                    if len(packet) < 8:
                        continue
                    stamp = struct.unpack_from("<Q", packet)[0]
                    if stamp <= consumed_us + 1:
                        continue
                    if (
                        len(packet) > 8
                        and 0 <= time.monotonic_ns() // 1000 - stamp < 15000
                    ):
                        prefix = packet[8:]
                        yield prefix, stamp, 0x84, 1
                    break
            f = sink.wait_frame(key_required=request)
            if peer is not None and f and f["online"]:
                consumed_us = max(consumed_us, int(f["encode_begin_ts"] * 1e6))
            if prefix is not None:
                # Accept the suffix only from the same sink timestamp, AU
                # prefix and next serial. An empty suffix aborts this AU.
                data = f["data"] if f and f["online"] else b""
                if (
                    len(data) > 6 + len(prefix)
                    and data[5] == 72
                    and (f["width"], f["height"]) == size
                    and not f["key"]
                    and abs(int(f["encode_begin_ts"] * 1e6) - stamp) <= 1
                    and data.startswith(prefix, 6)
                    and struct.unpack_from("<I", data)[0] == (serial + 1) & 0xFFFFFFFF
                ):
                    serial = (serial + 1) & 0xFFFFFFFF
                    last = time.monotonic()
                    yield data[6 + len(prefix) :], stamp, 0x44, data[4]
                else:
                    request = True
                    yield b"", stamp, 0x44, 0
                continue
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

        source = pattern.video("ml")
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
