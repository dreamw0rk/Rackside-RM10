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


def main():
    from codec.hybrid import Encoder, DmaFrame, library

    base = sys.stdin.buffer.read(SIZE)
    if len(base) != SIZE:
        raise ValueError("Missing replay frame")
    encoder = Encoder(library(), W, H)
    try:
        for i, raw in sequence(base):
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
