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
    if r.path in ("/ml", "/hy"):
        return web.Response(body=Path(r.path[1:] + ".log").read_bytes())
    ws = web.WebSocketResponse(compress=False)
    await ws.prepare(r)
    source = pattern.video(True)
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
for path in ["/video", "/clock", "/ml", "/hy"]:
    app.router.add_get(path, serve)
web.run_app(
    app, host=os.environ["RM10_BIND"], port=48375, ssl_context=sslctx, access_log=None
)
