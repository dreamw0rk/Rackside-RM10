"""Board-side authenticated administrator diagnostic, no frames saved or printed."""
import asyncio
from collections import Counter
import json
from pathlib import Path
import statistics
import struct
import sys
import time

import aiohttp
from kvmd.apps.media import nvt

async def start(client, fmt):
    ws = await client.ws_connect("http://localhost/ws")
    hello = await ws.receive_json(timeout=2)
    assert fmt in hello["event"]["video"]
    await ws.send_json({"event_type":"start","event":{"type":"video","format":fmt, "timing":2 if fmt=="hybrid" else 0}})
    return ws


async def check(seconds):
    source = Path("/dev/shm/kvmd::hybrid2::raw")
    if not source.exists():
        print("Waiting for an active KVM viewer", flush=True)
        for _ in range(90):
            if source.exists():
                break
            await asyncio.sleep(1)
    if not source.exists():
        raise RuntimeError("No active uStreamer raw sink")
    lib = nvt.library(Path(nvt.__file__).with_name("tiles.so"))
    counts, sizes, transitions = Counter(), Counter(), []
    timings = {"N": [], "H": [], "key": []}
    previous = None
    decoder = None
    async with aiohttp.ClientSession(connector=aiohttp.UnixConnector(path="/run/kvmd/media.sock")) as client:
        async with await start(client,"hybrid") as ws:
            start_time = time.monotonic()
            last_ping = 0
            while time.monotonic()-start_time < seconds:
                now = time.monotonic()
                if now-last_ping >= 1:
                    await ws.send_bytes(bytes([0]))
                    last_ping = now
                try:
                    packet = await ws.receive_bytes(timeout=.4)
                except TimeoutError:
                    continue
                if packet == bytes([255]):
                    counts["pong"] += 1
                    continue
                if packet[:3] == bytes([1,1,33]):
                    raise RuntimeError("Capture pipeline unavailable")
                assert len(packet)>=12 and packet[0] == 2
                key, fmt = bool(packet[1]), chr(packet[11])
                dma, grab, queue, encode, send = struct.unpack_from("<B4H",packet,2)
                if dma:
                    counts["dma"] += 1
                timings["key" if key else fmt].append((grab,queue,encode,send))
                if key:
                    counts["key"] += 1
                packet = bytes([1, int(key)]) + packet[11:]
                assert fmt in ["H","N"], "Encoder reported failure"
                counts[fmt] += 1
                sizes[fmt] += len(packet)
                if fmt != previous:
                    assert key, "Codec switch without a key"
                    previous = fmt
                    transitions.append([fmt,round(time.monotonic()-start_time,3)])
                    print("mode", transitions[-1],flush=True)
                if fmt == "N":
                    data = packet[3:]
                    geom = nvt.inspect(data)[0]
                    if not decoder or geom!=decoder.geometry:
                        if decoder:
                            decoder.close()
                        decoder = nvt.Receiver(lib,*geom)
                    decoder.decode(data)
                else:
                    assert packet[3:6] in (b"\0\0\1",b"\0\0\0")
            assert counts["N"] and counts["pong"]
            await ws.send_bytes(bytes([1]))
            for _ in range(30):
                p = await ws.receive_bytes(timeout=3)
                if p[:2] == b"\2\1":
                    counts["resync"] += 1
                    break
            assert counts["resync"]
        if decoder:
            decoder.close()
        async with await start(client,"h264") as ws:
            p = await ws.receive_bytes(timeout=5)
            assert p[:2] == b"\1\1"
            counts["avc_key"] += 1
    summary={}
    for mode, samples in timings.items():
        if samples:
            summary[mode]=[round(statistics.median(v)/1000,2) for v in zip(*samples)]
    print(json.dumps(dict(counts=counts, sizes=sizes, modes=transitions[:16],
                          median_ms=summary)), flush=True)


asyncio.run(check(int(sys.argv[1])))
