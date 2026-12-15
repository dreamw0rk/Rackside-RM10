"""Feed the actual Mac app via its video-only bench entry point, including IDRs."""

import os
import re
import struct
import subprocess
import sys
import time


def pack(*u):
    return struct.pack("<" + "I" * len(u), *u)


with (
    open(sys.argv[1], "rb") as src,
    open(sys.argv[2], "wb") as log,
    subprocess.Popen(
        [os.environ["EXE"], "--rm10-pipe"],
        stdin=subprocess.PIPE,
        stdout=log,
        stderr=subprocess.DEVNULL,
    ) as proc,
):
    try:
        stream = proc.stdin
        stream.write(pack(0x524D3130, 3, 0))
        start = time.monotonic()
        for i in range(180):
            size, key = struct.unpack("<II", src.read(8))
            assert 6 <= size <= 8388608 and key <= 1
            au = src.read(size)
            assert len(au) == size
            units = [
                (p[0] >> 1 & 63, b"\0\0\0\1" + p)
                for p in re.split(rb"\x00\x00\x00?\x01", au)
                if p
            ]
            fields = [
                ({32: 3, 33: 1, 34: 2}[n], p) for n, p in units if n in (32, 33, 34)
            ]
            fields.append((0, b"".join(p for n, p in units if n < 32 or n == 40)))
            assert fields[-1][1]
            if i:
                time.sleep(max(0, start + i / 60 - time.monotonic()))
            stream.write(
                pack(
                    i + 1,
                    key,
                    i * 1000 // 60,
                    len(fields),
                    sum(len(p) for n, p in fields),
                )
            )
            for n, p in fields:
                stream.write(pack(n, len(p)) + p)
            stream.flush()
            if not i:
                start = time.monotonic()
        assert not src.read(1)
    finally:
        proc.stdin.close()
        assert proc.wait(timeout=10) == 0, proc.returncode
