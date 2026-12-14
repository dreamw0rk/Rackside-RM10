"""KVMD local stream demand. AF_UNIX only, no input or media forwarding."""

import asyncio
import os
import stat
import time

import aiohttp


def wanted():
    try:
        f = os.stat("/run/rm10-moonlight/state/hdmi.lease", follow_symlinks=False)
        return stat.S_ISREG(f.st_mode) and 0 <= time.time() - f.st_mtime < 0.75
    except OSError:
        return False


async def main():
    while True:
        await asyncio.sleep(0.1)
        if not wanted():
            continue
        try:
            async with aiohttp.ClientSession(
                connector=aiohttp.UnixConnector(path="/run/kvmd/kvmd.sock")
            ) as session:
                async with session.ws_connect(
                    "http://localhost/ws?stream=1", heartbeat=10
                ) as ws:
                    while wanted() and not ws.closed:
                        try:
                            await ws.receive(timeout=0.2)
                        except asyncio.TimeoutError:
                            pass
        except (OSError, aiohttp.ClientError, asyncio.TimeoutError) as e:
            print("KVMD demand unavailable:", type(e).__name__, flush=True)
            await asyncio.sleep(0.5)


if __name__ == "__main__":
    asyncio.run(main())
