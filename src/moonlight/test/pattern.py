"""Reproducible 1080p60 or 1440p60 moving panel, synthesized on the RM10. Never opens HDMI."""

import ctypes as c
import os
import struct
import time


def now():
    return time.monotonic_ns() // 1000


def video(hybrid):
    V, Int, U, P = c.c_void_p, c.c_int, c.c_uint64, c.POINTER(c.c_int)
    c.CDLL("librockchip_mpp.so", mode=c.RTLD_GLOBAL)
    lib = c.CDLL("./pipeline.so")

    def bind(name, res, *args):
        f = getattr(lib, name)
        f.restype = res
        f.argtypes = args
        return f

    vf = bind("ve_frame_dma", Int, V, V, U, V, U, Int, Int, P)
    hf = bind("hy_frame", Int, V, V, U, Int, Int, U, Int, V, P, P)
    free = bind("hy_free" if hybrid else "ve_free", None, V)
    qhd = not hybrid and os.getenv("RM10_QHD") == "1"
    w, h = (2560, 1440) if qhd else (1920, 1080)
    enc = (
        bind("hy_create", V, Int, Int)(w, h)
        if hybrid
        else bind("ve_create", V, Int, Int, Int, Int, Int)(
            w, h, 265, int(os.environ.get("RM10_KBPS", "20000")), 0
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
    if qhd:
        from pathlib import Path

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
        with open("hy.log" if hybrid else "ml.log", "w", buffering=1) as stats:
            while True:
                i = prev + 1
                sleep = (base + i * 1000000 // 60 - now()) / 1e6
                if sleep > 0:
                    time.sleep(sleep)
                i = max(i, (now() - base) * 60 // 1000000)
                prev = i
                fcntl.ioctl(fd, 0x40086200, struct.pack("Q", 2))
                draw(src, scene, i, w)
                fcntl.ioctl(fd, 0x40086200, struct.pack("Q", 6))
                ask = False
                if not hybrid:
                    try:
                        ask = bool(os.read(0, 1024))
                    except BlockingIOError:
                        pass
                a = now()
                if hybrid:
                    n = hf(
                        enc, src, len(src), w, fd, a, 0, dst, c.byref(key), c.byref(dma)
                    )
                else:
                    key.value = i == 0 or ask
                    n = vf(
                        enc, src, len(src), dst, len(dst), key.value, fd, c.byref(dma)
                    )
                b = now()
                if n < 0:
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
                yield (
                    (
                        b"\x02"
                        + struct.pack(
                            "<BB4H", key.value, dma.value, 0, min(b - a, 65535), 0, 0
                        )
                        + body
                        if hybrid
                        else au
                    ),
                    a,
                    key.value | (2 if qhd else 0),
                    dma.value,
                )
    finally:
        free(enc)
        del src
        frame.close()
