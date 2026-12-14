#!/usr/bin/env python3
"""Validate a stream and optionally display the last received NV12 frame locally."""
import argparse
from pathlib import Path
import subprocess
import sys
import threading
import time

import nvt


class Display:
    """Only the display thread repeats frames. No idle video crosses SSH."""
    def __init__(self, w, h):
        self.proc = subprocess.Popen(
            ["ffplay", "-hide_banner", "-loglevel", "error", "-autoexit", "-an", "-framedrop",
             "-window_title", "RM10 · NV12", "-f", "rawvideo", "-video_size", f"{w}x{h}",
             "-pixel_format", "nv12", "-framerate", "30", "-i", "pipe:0"],
            stdin=subprocess.PIPE)
        self.frame = None
        self.done = threading.Event()
        self.thread = threading.Thread(target=self.paint, daemon=True)
        self.thread.start()

    def paint(self):
        try:
            deadline = time.monotonic()
            while not self.done.is_set():
                frame = self.frame
                if frame is not None:
                    self.proc.stdin.write(frame)
                    self.proc.stdin.flush()
                deadline = max(deadline+1/30, time.monotonic())
                self.done.wait(max(0, deadline-time.monotonic()))
        except BrokenPipeError:
            self.done.set()

    def close(self):
        self.done.set()
        self.thread.join(timeout=1)
        if self.thread.is_alive():
            self.proc.terminate()
            self.thread.join(timeout=1)
        try:
            self.proc.stdin.close()
        except BrokenPipeError:
            pass
        try:
            self.proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--lib", type=Path, default=Path(__file__).resolve().parent/"build/tiles.dylib")
    p.add_argument("--verify", action="store_true", help="validate without a viewer")
    args = p.parse_args()
    lib = nvt.library(args.lib)
    viewer = size = None
    count = 0
    try:
        for (w,h,_), _, frame in nvt.receive(lib, sys.stdin.buffer):
            count += 1
            if not args.verify:
                if size != (w,h):
                    if viewer:
                        viewer.close()
                    viewer = Display(w,h)
                    size = w,h
                if viewer.done.is_set():
                    break
                viewer.frame = frame
        nvt.check(count, "No NVT video")
        print(f"Validated {count} packets", file=sys.stderr)
    finally:
        if viewer:
            viewer.close()


if __name__ == "__main__":
    main()
