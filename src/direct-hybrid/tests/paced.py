"""Measure sustainable encoding with the latest complete frame at 60 Hz."""
from pathlib import Path
import json
import statistics
import sys
import time

import scenes
from codec import nvt
from codec.hybrid import Encoder, DmaFrame, library
from scenes import SIZE, W, H, pointer, rect

RATE = 60
SECONDS = 3


def generate(base, phase, i):
    buf = bytearray(base)
    if phase == "mouse":
        pointer(buf, i, W, H)
    elif phase == "scroll":
        rect(buf, base, 144, 146, 144, 146, W - 296, H - 296, (i + 1) * 10, W, H)
    elif phase in ("panel", "dense"):
        # Scroll part of a window under the 6% global motion threshold.
        # A separate pointer crosses static content outside that rectangle.
        step = 37 if phase == "dense" else 13
        rect(buf, base, 738, 480, 738, 480, 780, 140, (i+1)*step, W, H)
        pointer(buf, i, W, H)
    else:
        levels = bytes(max(16, min(235, x + i - 15)) for x in range(256))
        buf[:W * H] = base[:W * H].translate(levels)
    return bytes(buf)


def run(lib, base, phase):
    # Cycle 12 frames in memory so scene generation isn't part of the measured time.
    if phase == "dense":
        # Stable textured content, with the same geometry as the sparse panel.
        import random
        rng = random.Random(73)
        texture = bytearray(base)
        for y in range(480, 620):
            pos = y*W + 738
            texture[pos:pos+780] = rng.randbytes(780)
        base = bytes(texture)
    data = [generate(base, phase, i) for i in range(12)]
    enc = Encoder(lib, W, H)
    buffers = []
    imports = 0
    try:
        if "--dma" in sys.argv:
            for image in data:
                buffers.append(DmaFrame(image))
        start = time.monotonic()
        key = enc.encode(base, start)
        key_ms = (time.monotonic() - start) * 1000
        checks = [(base, key["data"][1:])]
        times = []
        counts = {"N": 0, "H": 0}
        sent = 0
        t0 = time.monotonic()
        idx = 0
        while idx < RATE * SECONDS:
            target = t0 + idx / RATE
            remaining = target - time.monotonic()
            if remaining > 0:
                time.sleep(remaining)
            now = time.monotonic()
            idx = max(idx, int((now - t0) * RATE))
            if idx >= RATE * SECONDS:
                break
            # The native worker already takes a snapshot from the capture buffer.
            raw = data[idx % len(data)]
            if buffers:
                dma = buffers[idx % len(buffers)]
                msg = enc.encode(dma.data, now, fd=dma.fd)
            else:
                msg = enc.encode(raw, now)
            times.append(1000 * (time.monotonic() - now))
            if msg:
                if msg["data"].startswith(b"N"):
                    checks.append((raw, msg["data"][1:]))
                counts[chr(msg["data"][0])] += 1
                sent += len(msg["data"]) + 2
                imports += int(msg["dma"])
            idx += 1
        if not times:
            raise RuntimeError("Missed the entire benchmark window")
        # Validate after the timing window, independently of the encoder's CRC.
        with nvt.Receiver(decoder, W, H, 32) as rx:
            for expected, packet in checks:
                if rx.decode(packet)[1] != expected:
                    raise ValueError("Lossless mismatch")
        print(json.dumps({
            "geometry": [W, H], "verified": len(checks)-1, "initial_ms": round(key_ms, 2),
            "scene": phase, "dma_imports": imports,
            "packets": counts,
            "fps": round(sum(counts.values()) / SECONDS, 2),
            "median_ms": round(statistics.median(times), 2),
            "p95_ms": round(sorted(times)[int(len(times) * .95)], 2),
            "bytes": sent,
        }), flush=True)
    finally:
        enc.close()
        for dma in buffers:
            dma.close()


def verify_edges(lib, base):
    enc = Encoder(lib, W, H)
    try:
        with nvt.Receiver(decoder, W, H, 32) as rx:
            for i, step in enumerate((0, 9, -8, -17, 11, 11, 11, 0)):
                target = bytearray(base)
                rect(target, base, 144, 146, 144, 146, W-296, H-296, step, W, H)
                if i == 5:
                    target[-1] ^= 1
                packet = enc.encode(bytes(target), 10 + i/60, request=i == 7)
                if not packet or packet["data"][0] != ord("N") or rx.decode(packet["data"][1:])[1] != target:
                    raise ValueError(f"Incorrect scroll or chroma at {step}")
                if enc.encode(bytes(target), 10 + i/60 + 0.001):
                    raise ValueError("Unchanged frame was sent")
    finally:
        enc.close()


if __name__ == "__main__":
    lib = library()
    base = sys.stdin.buffer.read(SIZE)
    if len(base) != SIZE:
        raise ValueError("Missing packed 1080p NV12 input")
    decoder = nvt.library(Path(nvt.__file__).with_name("tiles.so"))
    if "--qhd" in sys.argv:
        base = scenes.tile_qhd(base)
        W, H = 2560, 1440
    for phase in ("mouse", "scroll", "panel", "dense", "fade"):
        run(lib, base, phase)
    verify_edges(lib, base)
