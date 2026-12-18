"""Exercise the actual HEVC decoder and Metal path with partial and malformed RM10 metadata."""
from concurrent.futures import ThreadPoolExecutor
import re
import struct
import subprocess as sp
import sys
import time
from threading import Event


def unit(height, color, count=1, width=2304):
    return sp.check_output(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
                            f"color=c={color}:s={width}x{height}", "-frames:v", str(count),
                            "-c:v", "hevc_videotoolbox", "-bf", "0", "-g", "150", "-b:v", "20M", "-bsf:v", "hevc_metadata=aud=insert", "-f", "hevc", "pipe:1"])


def grid(mask, aux, version=2, generation=0x80000001):
    size = 20 + len(mask) + len(aux)
    s = bytearray(b"\0\0\0\1\x50\1\5" + b"\xff"*(size//255) + bytes([size % 255]))
    s += bytes.fromhex("3245c57371b642839aa63132324856")+bytes([version])
    for b in generation.to_bytes(4, "big") + mask + aux:
        if b <= 3 and s.endswith(b"\0\0"):
            s.append(3)
        s.append(b)
    return s + b"\x80"


def feed(exe, rgb=False, wide=False, size=(2304,1440), version=2):
    width,height=(1920,1080) if rgb and not wide else size
    parts = [b"\0\0\0\1"+a for a in re.split(b"\0\0\0?\1", unit(height, "gray", 100, width)) if a]
    ps = [(k, next(a for a in parts if a[4] >> 1 == n)) for k, n in [(3, 32), (1, 33), (2, 34)]]
    pictures = []
    for a in parts:
        if a[4] >> 1 == 35:
            pictures.append(bytearray())
        if a[4] >> 1 < 32:
            pictures[-1] += a
    assert len(pictures) == 100
    aux = unit(height if rgb else height//3, "silver", width=width)
    tiles = ((width+63)//64)*((height+31)//32)
    length = (tiles+7)//8
    full = ((1<<tiles)-1).to_bytes(length,"little")
    half = bytes(b & 0x55 for b in full)
    invalid = b"\xff"*length
    with ThreadPoolExecutor(1) as pool, sp.Popen([exe, "--rm10-pipe"], stdin=sp.PIPE,
                                                stdout=sp.PIPE, stderr=sp.DEVNULL) as app:
        # Cold launches can fill the pipe before Metal is ready. Wait for
        # the first hardware completion before timing the rest of the grid.
        ready = Event()
        def collect():
            rows = []
            for line in app.stdout:
                if line.startswith(b"RM10 "):
                    row = line.split()
                    rows.append(row)
                    if row[1:3] == [b"G", b"1"]:
                        ready.set()
            return rows
        log = pool.submit(collect)
        app.stdin.write(struct.pack("<III", 0x524d3130, 5, 0))
        for n in range(1, 101):
            mask = half if n <= 40 else invalid if n <= 60 else full
            sei = grid(mask, aux if n < 6 else b"", 7 if 40<n<=60 and version==6 else version) if n <= 80 else b""
            if rgb:
                # 30 x 34 tiles, of which the last row has only 24 scanlines.
                mask = b"\x55"*127 + b"\x05" + bytes(75)
                if n>40: mask=b"\xff"*127+b"\x0f"+bytes(75)
                if 40<n<=50: mask=mask[:128]+b"\1"+bytes(74)
                if 80<n<=90: mask=bytes(127)+b"\x08"+bytes(75)
                if wide:
                    mask = half if n<=40 else invalid if n<=50 else full
                    if 80<n<=90: mask=bytes(202)+b"\x08"
                sei=grid(mask,aux if n<6 else b"",2 if 90<n<=95 else 3,2 if 50<n<=60 else 1) if n<=95 else b""
            key = int(16 <= (pictures[n-1][4] >> 1) <= 23)
            fragments = (ps if key else []) + [(0, pictures[n-1] + sei)]
            app.stdin.write(struct.pack("<5I", n, key, n*1000//60, len(fragments), sum(len(b) for _, b in fragments)))
            for k, data in fragments:
                app.stdin.write(struct.pack("<II", k, len(data)) + data)
            app.stdin.flush()
            if n == 1 and not ready.wait(5):
                app.kill()
                raise TimeoutError("no GPU completion for initial test frame")
            time.sleep(.022)
        app.stdin.close()
        assert app.wait(timeout=10) == 0
        rows = log.result()
    blocks = {int(n):int(b) for _, k, n, _, b in rows if k == b"B"}
    gpu = {int(n):int(b) for _, k, n, _, b in rows if k == b"G"}
    checks = ([(11,40,510), (41,50,0), (51,60,0), (61,80,1020), (81,90,1), (91,95,0), (96,100,0)] if rgb else
              [(11,40,tiles//2), (41,60,0), (61,80,tiles), (81,100,0)])
    if wide: checks=[(lo,hi,{510:810,1020:1620}.get(c,c)) for lo,hi,c in checks]
    for start, end, count in checks:
        errors = {n: blocks.get(n) for n in range(start,end+1) if blocks.get(n) != count}
        assert not errors, (f"expected {count} tiles, None means missing GPU result", errors)
        flags = [gpu[n] for n in range(start,end+1) if n in gpu]
        assert len(flags) >= end-start-2 and all(bool(f & 1) == bool(count) for f in flags), (start, len(flags), flags)
        print(f"{start}–{end}   {count}/{tiles} tiles    {len(flags)} GPU completions")


if __name__ == "__main__":
    for version, size in [(2,(2304,1440)),(4,(1920,1080)),(5,(1920,1200)),(6,(2560,1440)),(7,(3440,1440))]:
        print("Adaptive 4:2:2", size, flush=True)
        feed(sys.argv[1],size=size,version=version)
    feed(sys.argv[1],rgb=True)
    feed(sys.argv[1],rgb=True,wide=True)
