"""Keep a single local KVMD stream open and forward only validated pointer events."""

import asyncio
import json
import os
import pwd
import socket
import struct
from pathlib import Path


SOCKET = Path("/run/rm10-moonlight/mouse/bridge.sock")
EVENT = struct.Struct(">Bhhhh")
LOW = -32768
HIGH = 32767
W, H = 1919, 1079  # Last pixel on the 1920 x 1080 surface.


def signed_coord(pos, last):
    # moonlight-common-c sends the last valid coordinate as its reference.
    return round(max(0, min(last, pos)) * 65535 / last) + LOW


def rel(dx, dy):
    # KVMD accepts a sequence of byte-sized deltas in one binary message.
    # Keep both axes synchronized when one delta spans several reports.
    dx = max(-W, min(W, dx))
    dy = max(-H, min(H, dy))
    n = (max(abs(dx), abs(dy)) + 126) // 127
    if not n:
        return []
    buf = bytearray([4, 0])
    x = y = 0
    for i in range(1, n + 1):
        nx, ny = round(dx * i / n), round(dy * i / n)
        buf.extend(struct.pack(">bb", nx - x, ny - y))
        x, y = nx, ny
    return [bytes(buf)]


class Pointer:
    def __init__(self, absolute=True):
        self.absolute = absolute
        self.position = None
        self.buttons = set()
        self.wheel = [0, 0]

    def set_mode(self, absolute):
        if isinstance(absolute, bool) and self.absolute != absolute:
            self.absolute = absolute
            self.position = None

    def handle(self, kind, x, y, w, h):
        if kind == 1 and w > 0 and h > 0:
            old = self.position
            self.position = (max(0, min(w, x)) * W / w, max(0, min(h, y)) * H / h)
            if self.absolute:
                return [struct.pack(">Bhh", 3, signed_coord(x, w), signed_coord(y, h))]
            if old is None:
                return []
            return rel(
                round(self.position[0]) - round(old[0]),
                round(self.position[1]) - round(old[1]),
            )
        if kind == 2:
            if not self.absolute:
                return rel(x, y)
            if not (x or y):
                return []
            # HDMI contains no cursor coordinates. Seed the first relative
            # motion at the centre until an absolute sample is received.
            a, b = self.position or (W / 2, H / 2)
            a, b = max(0, min(W, a + x)), max(0, min(H, b + y))
            self.position = (a, b)
            return [struct.pack(">Bhh", 3, signed_coord(a, W), signed_coord(b, H))]
        if kind == 3 and 0x110 <= x <= 0x114 and y in (0, 1):
            if bool(y) == (x in self.buttons):
                return []
            if y:
                self.buttons.add(x)
            else:
                self.buttons.remove(x)
            return [struct.pack(">BBH", 2, 0x80 | y, x)]
        if kind == 4:
            ticks = []
            for i, v in enumerate((x, y)):
                total = self.wheel[i] + v
                whole = int(total / 120)
                self.wheel[i] = total - whole * 120
                ticks.append(max(-127, min(127, whole)))
            if any(ticks):
                return [struct.pack(">BBbb", 5, 0, *ticks)]
        return []

    def release(self):
        return [self.handle(3, b, 0, 0, 0)[0] for b in sorted(self.buttons)]


def authorized(sock):
    # Only the unprivileged GameStream service can submit pointer records.
    pid, uid, _ = struct.unpack(
        "3i", sock.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12)
    )
    if uid != pwd.getpwnam("kvmd").pw_uid:
        return False
    return (
        "0::/system.slice/rm10-moonlight.service"
        in Path(f"/proc/{pid}/cgroup").read_text().splitlines()
    )


async def monitor(ws, mouse):
    import aiohttp

    async for msg in ws:
        if msg.type == aiohttp.WSMsgType.TEXT:
            body = json.loads(msg.data)
            if body.get("event_type") == "hid":
                mouse.set_mode(body.get("event", {}).get("mouse", {}).get("absolute"))


async def forward(reader, ws, mouse):
    totals = [0] * 5
    try:
        while not ws.closed:
            data = await asyncio.wait_for(reader.readexactly(EVENT.size), timeout=2)
            kind, *args = EVENT.unpack(data)
            if not kind:
                continue
            for payload in mouse.handle(kind, *args):
                await ws.send_bytes(payload)
                totals[kind] += 1
                if totals[kind] == 1:
                    print(
                        "KVMD pointer active",
                        ("", "absolute", "relative", "button", "wheel")[kind],
                        flush=True,
                    )
    finally:
        if not ws.closed:
            for payload in mouse.release():
                await ws.send_bytes(payload)
        print("KVMD mouse reports abs/rel/button/wheel", *totals[1:], flush=True)


async def session(reader, writer):
    import aiohttp

    try:
        if not authorized(writer.get_extra_info("socket")):
            return
        async with aiohttp.ClientSession(
            connector=aiohttp.UnixConnector(path="/run/kvmd/kvmd.sock"),
            timeout=aiohttp.ClientTimeout(total=2),
        ) as client:
            async with client.get("http://localhost/hid") as resp:
                resp.raise_for_status()
                state = (await resp.json())["result"]["mouse"]
            mouse = Pointer(state["absolute"])
            async with client.ws_connect(
                "http://localhost/ws?stream=1", heartbeat=10
            ) as ws:
                print("KVMD local mouse ready", flush=True)
                tasks = {
                    asyncio.create_task(monitor(ws, mouse)),
                    asyncio.create_task(forward(reader, ws, mouse)),
                }
                try:
                    done, _ = await asyncio.wait(
                        tasks, return_when=asyncio.FIRST_COMPLETED
                    )
                    for t in done:
                        t.result()
                finally:
                    for t in tasks:
                        t.cancel()
                    await asyncio.gather(*tasks, return_exceptions=True)
    except asyncio.IncompleteReadError:
        pass
    except (
        OSError,
        aiohttp.ClientError,
        asyncio.TimeoutError,
        ValueError,
        KeyError,
    ) as exc:
        print("KVMD stream retry", type(exc).__name__, flush=True)
    finally:
        writer.close()


async def main():
    SOCKET.unlink(missing_ok=True)
    async with await asyncio.start_unix_server(
        session, path=str(SOCKET), limit=8192
    ) as server:
        os.chmod(SOCKET, 0o660)
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main())
