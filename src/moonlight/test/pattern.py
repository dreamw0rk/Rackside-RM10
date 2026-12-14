"""Reproducible 1080p60 or 1440p60 moving panel, synthesized on the RM10. Never opens HDMI."""

import ctypes as c
import os
from pathlib import Path
import struct
import time


def now():
    return time.monotonic_ns() // 1000


def board_sample(output, i):
    # Counters for the entire board. Use deltas within a run, excluding startup.
    cpu = Path("/proc/stat").read_text().splitlines()[0].split()
    ticks = list(map(int, cpu[1:9]))
    tx = int(Path("/sys/class/net/eth0/statistics/tx_bytes").read_text())
    temp = int(Path("/sys/class/thermal/thermal_zone0/temp").read_text())
    print(i, now(), tx, sum(ticks), ticks[3] + ticks[4], temp, file=output)


def video(mode, width=None, kbps=None, *, collect_board=True, after_send=None):
    sizes = ((1920, 1080), (2560, 1440), (2304, 1440), (1920, 1200))
    if mode == "ml":
        index = int(os.environ["RM10_FIXTURE_MODE"])
        kbps = int(os.environ["RM10_KBPS"])
    elif mode in ("hy", "ws"):
        index = {1920: 0, 2560: 1, 2304: 2}[width]
    else:
        raise ValueError("unknown test transport")
    if index not in (0, 1, 2) or not 1000 <= kbps <= 60000:
        raise ValueError("unsupported benchmark mode")
    hybrid = mode == "hy"
    if hybrid and kbps != 20000:
        raise ValueError("Hybrid target is 20 Mbps")
    w, h = sizes[index]
    V, Int, U, P = c.c_void_p, c.c_int, c.c_uint64, c.POINTER(c.c_int)
    c.CDLL("librockchip_mpp.so", mode=c.RTLD_GLOBAL)
    lib = c.CDLL("./pipeline.so")

    def bind(name, res, *args):
        f = getattr(lib, name)
        f.restype = res
        f.argtypes = args
        return f

    import sys

    # Volatile opt-in on the tested kernel. "join" keeps the same bitstream
    # as "early", but withholds both slices until the full frame is ready.
    layout = "whole"
    if mode == "ml" and Path("slice-mode").is_file():
        layout = Path("slice-mode").read_text().strip()
    if layout not in ("whole", "join", "early"):
        raise ValueError("unknown slice mode")
    rows = 0
    if layout != "whole":
        if (w, h) != (2304, 1440) or os.uname().release != "6.12.69-rm10-slice1":
            raise RuntimeError("slice polling requires the tested VEPU511 kernel")
        rows = 23
    cb = c.CFUNCTYPE(None, V, V, U)
    vf = bind("ve_frame_parts", Int, V, V, U, V, U, Int, Int, P, cb, V)
    first = prefix = sent = 0
    failed = False

    @cb
    def ready(_, data, length):
        nonlocal first, prefix, sent, failed
        first, prefix = now(), length
        if layout != "early" or key.value or length < 4096:
            return
        try:
            pipe = sys.stdout.buffer
            pipe.write(struct.pack("<IQB", length, a, 0x80 | (index << 1)))
            pipe.write(c.string_at(data, length))
            pipe.flush()
            sent = length
        except Exception:
            failed = True

    hf = bind("hy_frame", Int, V, V, U, Int, Int, U, Int, V, P, P)
    free = bind("hy_free" if hybrid else "ve_free", None, V)
    enc = (
        bind("hy_create", V, Int, Int)(w, h)
        if hybrid
        else bind("ve_create_parts", V, Int, Int, Int, Int, Int, Int)(
            w, h, 265, kbps, 0, rows
        )
    )
    if not enc:
        raise RuntimeError("No MPP")
    # Use the same DMA allocation path as the Direct Hybrid replay tests.
    src = c.create_string_buffer(w * h * 3 // 2)
    dst = c.create_string_buffer(8 << 20)
    c.memset(src, 46, w * h)
    c.memset(c.addressof(src) + w * h, 128, w * h // 2)
    import fcntl
    import random

    from native import DmaFrame

    frame = DmaFrame(src.raw)
    src = frame.data
    fd = frame.fd
    rng = random.Random(873)
    panel = b"".join(
        (bytes([225]) * 4 + bytes([35]) * 4 + bytes([204]) * 4 + bytes([32]) * 4) * 75
        if j % 26 in range(6, 16)
        else (bytes([146 + j % 80]) * 1200)
        for j in range(780)
    )
    # Vertical strokes with deterministic gaps, inset image with fine detail.
    panel = bytearray(panel)
    for j in range(780):
        for k in range(0, 1200, 48):
            if (j // 26 * 3 + k // 48) % 7 < 2:
                panel[j * 1200 + k : j * 1200 + k + 48] = bytes([219]) * 48
        panel[j * 1200 + 750 : j * 1200 + 1150] = bytes(
            (x >> 2) + 90 for x in rng.randbytes(400)
        )
    scene = bytes(panel)
    if h == 1440:
        scene = Path("qhd.nv12").read_bytes()
        if len(scene) != 1200 * 780 * 3 // 2:
            raise ValueError("Bad QHD panel")
    draw = c.CDLL("./draw.so").draw
    draw.argtypes = V, V, Int, Int
    draw.restype = None
    key = Int()
    dma = Int()
    base = now() + 30000
    prev = -1
    try:
        with (
            open(mode + ".log", "w", buffering=1) as stats,
            open(mode + ".board", "w", buffering=1) as counters,
            open(mode + ".parts", "w", buffering=1) as parts,
        ):
            next_sample = 0
            while True:
                i = prev + 1
                sleep = (base + i * 1000000 // 60 - now()) / 1e6
                if sleep > 0:
                    time.sleep(sleep)
                i = max(i, (now() - base) * 60 // 1000000)
                prev = i
                if collect_board and i >= next_sample:
                    board_sample(counters, i)
                    next_sample = i + 15
                fcntl.ioctl(fd, 0x40086200, struct.pack("Q", 2))
                draw(src, scene, i, w)
                fcntl.ioctl(fd, 0x40086200, struct.pack("Q", 6))
                ask = False
                if mode == "ml":
                    try:
                        ask = bool(os.read(0, 1024))
                    except BlockingIOError:
                        pass
                first = prefix = sent = 0
                a = now()
                if hybrid:
                    n = hf(
                        enc, src, len(src), w, fd, a, 0, dst, c.byref(key), c.byref(dma)
                    )
                else:
                    key.value = i == 0 or ask
                    n = vf(
                        enc,
                        src,
                        len(src),
                        dst,
                        len(dst),
                        key.value,
                        fd,
                        c.byref(dma),
                        ready if rows else cb(),
                        None,
                    )
                b = now()
                if failed or n < 0 or (sent and sent >= n):
                    raise RuntimeError("MPP error")
                if not n:
                    continue
                body = dst[:n]
                typ = body[:1] if hybrid else b"H"
                if i > 120 and typ == b"H" and not dma.value:
                    raise RuntimeError("DMA import failed")
                au = body[1:] if hybrid else body
                # Correlate access units after depacketization, ignoring start-code length.
                raw = au.rstrip(b"\x00")
                mark = raw[-24:].hex()
                print(i, a, b, typ.decode(), len(raw), mark, file=stats)
                print(i, a, first or b, b, prefix, n, sent, file=parts)
                try:
                    yield (
                        (
                            b"\x02"
                            + struct.pack(
                                "<BB4H",
                                key.value,
                                dma.value,
                                0,
                                min(b - a, 65535),
                                0,
                                0,
                            )
                            + (body if hybrid else b"H" + au)
                            if mode != "ml"
                            else au[sent:]
                        ),
                        a,
                        key.value | (index << 1) | (0x40 if sent else 0),
                        dma.value,
                    )
                finally:
                    # The local receiver checks the complete original AU. Hash
                    # only after both pipe writes so it is outside latency.
                    if after_send is not None:
                        after_send(au)
    finally:
        free(enc)
        del src
        frame.close()
