"""Run the shipping encoder on the device with a single saved 1080p source."""
import struct
import sys
import time

from scenes import frames, SIZE, W, H, FPS


def sequence(base):
    for i, raw in frames(base):
        yield i, raw
    # Fifty-nine full-window brightness changes, then hold the last image.
    # This defeats exact block reuse while remaining easy for a video codec.
    for step in range(60):
        y = bytes(max(16, min(235, x+step%30-15)) for x in range(256))
        raw = base[:W*H].translate(y) + base[W*H:]
        yield 300+step, raw
    for i in range(360,420):
        yield i, raw


def qhd_sequence(base):
    # A compact real-codec sample for browser NV12/HEVC transition tests.
    import scenes
    base = scenes.tile_qhd(base)
    yield 0, base
    for i in range(1, 25):
        buf = bytearray(base)
        scenes.rect(buf, base, 144, 146, 144, 146, 2264, 1144, i*9, 2560, 1440)
        yield i, bytes(buf)
    end = 2560*1440
    for i in range(25, 55):
        lut = bytes(max(16, min(235, x + i - 40)) for x in range(256))
        raw = base[:end].translate(lut) + base[end:]
        yield i, raw
    for i in range(55, 67):
        yield i, raw


def main():
    from codec.hybrid import Encoder, DmaFrame, library

    base = sys.stdin.buffer.read(SIZE)
    if len(base) != SIZE:
        raise ValueError("Missing replay frame")
    qhd = "--qhd" in sys.argv
    source = qhd_sequence if qhd else sequence
    encoder = Encoder(library(), 2560 if qhd else W, 1440 if qhd else H)
    try:
        for i, raw in source(base):
            dma = DmaFrame(raw) if "--dma" in sys.argv else None
            try:
                start = time.perf_counter_ns()
                packet = (encoder.encode(dma.data, i/FPS, fd=dma.fd) if dma
                          else encoder.encode(raw, i/FPS))
                us = (time.perf_counter_ns()-start)//1000
                if dma and packet and packet["data"].startswith(b"H") and not packet["dma"]:
                    raise RuntimeError("Expected a successful MPP DMA import")
            finally:
                if dma:
                    dma.close()
            data = bytes((1, int(packet["key"]))) + packet["data"] if packet else b""
            sys.stdout.buffer.write(struct.pack("<III", i, len(data), us) + data)
    finally:
        encoder.close()


if __name__ == "__main__":
    main()
