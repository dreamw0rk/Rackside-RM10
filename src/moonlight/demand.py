"""Keep a single local KVMD stream open and forward validated mouse and keyboard events."""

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
# KVMD keyboard evdev codes, excluding power, suspend and consumer controls.
KEYS = frozenset(
    (
        *range(1, 84),
        86,
        87,
        88,
        *range(96, 101),
        *range(102, 112),
        119,
        125,
        126,
        *range(183, 195),
    )
)


def signed_coord(pos, last):
    # moonlight-common-c sends the last valid coordinate as its reference.
    return round(max(0, min(last, pos)) * 65535 / last) + LOW


def rel(dx, dy, width, height):
    # KVMD accepts a sequence of byte-sized deltas in one binary message.
    # Keep both axes synchronized when one delta spans several reports.
    dx = max(-width, min(width, dx))
    dy = max(-height, min(height, dy))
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


class Hid:
    def __init__(self, absolute=True):
        self.absolute = absolute
        self.position = None
        self.buttons = set()
        self.keys = {}
        self.last = (1919, 1079)
        self.wheel = [0, 0]

    def set_mode(self, absolute):
        if isinstance(absolute, bool) and self.absolute != absolute:
            self.absolute = absolute
            self.position = None

    def handle(self, kind, x, y, w, h):
        if (
            kind == 0
            and (x, y) in ((1920, 1080), (2560, 1440), (2304, 1440), (1920, 1200), (3440, 1440))
            and self.last != (x - 1, y - 1)
        ):
            self.last = (x - 1, y - 1)
            self.position = None
        if kind == 5 and x in KEYS and y in (0, 1) and w == h == 0:
            if bool(y) == (x in self.keys):
                return []
            if y:
                self.keys[x] = None
            else:
                del self.keys[x]
            return [struct.pack(">BBH", 1, 0x80 | y, x)]
        W, H = self.last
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
                W,
                H,
            )
        if kind == 2:
            if not self.absolute:
                return rel(x, y, W, H)
            if not (x or y):
                return []
            # HDMI contains no cursor coordinates. Seed the first relative
            # motion at the centre until an absolute sample is received.
            a, b = self.position or (W / 2, H / 2)
            # Game mode sends unscaled relative counts. Preserve the fraction
            # of the desktop covered by a swipe when HDMI switches to QHD.
            # Keep subpixel motion until conversion to the USB coordinate range.
            a = max(0, min(W, a + x * (W + 1) / 1920))
            b = max(0, min(H, b + y * (H + 1) / 1080))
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
        reports = [self.handle(3, b, 0, 0, 0)[0] for b in sorted(self.buttons)]
        reports.extend(
            self.handle(5, k, 0, 0, 0)[0] for k in reversed(tuple(self.keys))
        )
        return reports


def authorized(sock):
    # Only the unprivileged GameStream service can submit input records.
    pid, uid, _ = struct.unpack(
        "3i", sock.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12)
    )
    if uid != pwd.getpwnam("kvmd").pw_uid:
        return False
    return (
        "0::/system.slice/rm10-moonlight.service"
        in Path(f"/proc/{pid}/cgroup").read_text().splitlines()
    )


async def monitor(ws, hid):
    import aiohttp

    async for msg in ws:
        if msg.type == aiohttp.WSMsgType.TEXT:
            body = json.loads(msg.data)
            if body.get("event_type") == "hid":
                hid.set_mode(body.get("event", {}).get("mouse", {}).get("absolute"))


async def batches(reader):
    # Read already buffered data only. A single event is delivered immediately.
    tail = b""
    while True:
        data = await asyncio.wait_for(reader.read(EVENT.size * 64), timeout=2)
        if not data:
            raise asyncio.IncompleteReadError(tail, EVENT.size)
        data = tail + data
        n = len(data) // EVENT.size * EVENT.size
        tail = data[n:]
        yield EVENT.iter_unpack(data[:n])


def reports(events, hid):
    # Integrate all deltas, including edge clamping. Emit only the latest
    # absolute USB position per burst. Never reorder a button, key or scroll
    # relative to movement. Raw USB relative reports must all reach the host.
    pending = None
    for kind, *args in events:
        if pending and kind not in (1, 2):
            yield pending
            pending = None
        for payload in hid.handle(kind, *args):
            if payload[0] == 3:
                pending = kind, payload
            else:
                yield kind, payload
    if pending:
        yield pending


async def forward(reader, ws, hid):
    totals = [0] * 5
    try:
        async for events in batches(reader):
            if ws.closed:
                return
            for kind, payload in reports(events, hid):
                await ws.send_bytes(payload)
                if kind == 5:
                    continue  # Never log keyboard activity.
                totals[kind] += 1
                if totals[kind] == 1:
                    print(
                        "KVMD pointer active",
                        ("", "absolute", "relative", "button", "wheel")[kind],
                        flush=True,
                    )
    finally:
        if not ws.closed:
            for payload in hid.release():
                await ws.send_bytes(payload)
        print("KVMD mouse reports abs/rel/button/wheel", *totals[1:], flush=True)


async def fallback(client, marker):
    # Keep the HID websocket alive across a hardware failure. Request the
    # standard uStreamer only once the exclusive ISP path has relinquished it.
    while marker.exists():
        await asyncio.sleep(0.1)
    async with client.ws_connect("http://localhost/ws?stream=1", heartbeat=10) as ws:
        async for _ in ws:
            pass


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
            hid = Hid(state["absolute"])
            marker = SOCKET.parents[1] / "early"
            early = marker.is_file()
            async with client.ws_connect(
                f"http://localhost/ws?stream={int(not early)}", heartbeat=10
            ) as ws:
                print("KVMD local HID ready", flush=True)
                tasks = {
                    asyncio.create_task(monitor(ws, hid)),
                    asyncio.create_task(forward(reader, ws, hid)),
                }
                if early:
                    tasks.add(asyncio.create_task(fallback(client, marker)))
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
