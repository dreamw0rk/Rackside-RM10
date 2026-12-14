"""Measure sustainable encoding with the latest complete frame at 60 Hz."""
import json
import statistics
import sys
import time

from codec.hybrid import Encoder, DmaFrame, library
from scenes import SIZE, W, H, pointer, rect

RATE = 60
SECONDS = 3


def generate(base, phase, i):
    buf = bytearray(base)
    if phase == "mouse":
        pointer(buf, i)
    elif phase == "scroll":
        rect(buf, base, 144, 146, 144, 146, 1624, 784, (i + 1) * 10)
    else:
        levels = bytes(max(16, min(235, x + i - 15)) for x in range(256))
        buf[:W * H] = base[:W * H].translate(levels)
    return bytes(buf)


def run(lib, base, phase):
    # Cycle 12 frames in memory so scene generation isn't part of the measured time.
    data = [generate(base, phase, i) for i in range(12)]
    enc = Encoder(lib, W, H)
    buffers = []
    imports = 0
    try:
        if "--dma" in sys.argv:
            for image in data:
                buffers.append(DmaFrame(image))
        enc.encode(base, time.monotonic())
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
                counts[chr(msg["data"][0])] += 1
                sent += len(msg["data"]) + 2
                imports += int(msg["dma"])
            idx += 1
        if not times:
            raise RuntimeError("Missed the entire benchmark window")
        print(json.dumps({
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


if __name__ == "__main__":
    lib = library()
    base = sys.stdin.buffer.read(SIZE)
    if len(base) != SIZE:
        raise ValueError("Missing packed 1080p NV12 input")
    for phase in ("mouse", "scroll", "fade"):
        run(lib, base, phase)
