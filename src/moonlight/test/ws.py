"""Synthetic-only comparison fixture, DHY2 timing v2 messages over TLS."""

import asyncio
import hmac
import os
import ssl
import sys
from pathlib import Path

from aiohttp import web

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pattern


async def serve(r):
    if r.remote != os.environ["RM10_PEER"] or not hmac.compare_digest(
        r.headers.get("Authorization", ""), token
    ):
        raise web.HTTPForbidden()
    if r.path == "/clock":
        return web.Response(text=str(pattern.now()))
    if r.path != "/video":
        return web.Response(body=Path(reports[r.path]).read_bytes())
    mode = r.query.get("mode", "hy")
    width = r.query.get("width", "1920")
    rate = r.query.get("kbps", "20000")
    if (
        mode not in ("hy", "ws")
        or width not in ("1920", "2304", "2560")
        or not rate.isascii()
        or not rate.isdigit()
        or len(rate) > 5
        or not 1000 <= int(rate) <= 60000
        or (mode == "hy" and int(rate) != 20000)
    ):
        raise web.HTTPBadRequest()
    ws = web.WebSocketResponse(compress=False)
    await ws.prepare(r)
    source = pattern.video(mode, int(width), int(rate))
    try:
        while not ws.closed:
            body, *_ = await asyncio.to_thread(next, source)
            await ws.send_bytes(body)
    finally:
        source.close()
    return ws


token = Path("token").read_text().strip()
assert len(token) == 64
sslctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
sslctx.load_cert_chain("bench.crt", "bench.key")
app = web.Application()
reports = {"/ingress": "ingress.log"}
for name in ("ml", "hy", "ws"):
    reports["/" + name] = name + ".log"
    reports["/" + name + ".board"] = name + ".board"
for path in ["/video", "/clock", *reports]:
    app.router.add_get(path, serve)
web.run_app(
    app, host=os.environ["RM10_BIND"], port=48375, ssl_context=sslctx, access_log=None
)
