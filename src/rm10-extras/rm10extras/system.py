"""The System page: the two firmware images, time servers, logs, restart and factory reset.

Web socket only (behind the web login):
  GET  /api/extras/system/state          {"firmware": sys-apply firmware, "time": {...}}
  POST /api/extras/system/ntp            {"servers": ["name or address", ...]}; [] keeps the defaults
  GET  /api/extras/system/logs           a .tar.gz of the logs
  POST /api/extras/system/restart        {}
  POST /api/extras/system/rollback       {}: the other image boots once at the next start, then restarts
  POST /api/extras/system/factory-reset  {}: erases the settings, then restarts
"""

import asyncio
import json
import os
import time

from aiohttp import web

from .errors import BadRequest, HelperError, run_helper
from .network import body_of

SYS = "/usr/libexec/rm10-extras/sys-apply"
NET = "/usr/libexec/rm10-extras/net-apply"
NTP_SAVED = "/userdata/system/network/ntp"
BASE = "/api/extras/system"


async def _out(*cmd: str, timeout: float = 60) -> bytes:
    proc = await asyncio.create_subprocess_exec(
        *cmd, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE,
    )
    try:
        (out, err) = await asyncio.wait_for(proc.communicate(), timeout)
    except asyncio.TimeoutError:
        try:
            proc.kill()
        except (PermissionError, ProcessLookupError):
            pass
        try:
            await asyncio.wait_for(proc.wait(), 1)
        except (asyncio.TimeoutError, PermissionError, ProcessLookupError):
            pass
        raise HelperError(f"{cmd[-1]} took too long")
    if proc.returncode != 0:
        text = err.decode("utf-8", "replace").strip().splitlines()
        if proc.returncode == 2:
            raise BadRequest(text[-1] if text else "Refused")
        raise HelperError(text[-1] if text else f"{cmd[-1]} failed ({proc.returncode})")
    return out


def properties(text: str) -> dict:
    out = {}
    for line in text.splitlines():
        (key, sep, value) = line.partition("=")
        if sep:
            out[key] = value
    return out


def servers_of(body: dict) -> list[str]:
    servers = body.get("servers")
    if not isinstance(servers, list) or not all(isinstance(s, str) for s in servers):
        raise BadRequest("servers must be a list of names")
    return [s.strip() for s in servers if s.strip()]


async def _time() -> dict:
    show = properties((await _out("timedatectl", "show")).decode())
    sync = properties((await _out("timedatectl", "show-timesync")).decode())
    try:
        with open(NTP_SAVED) as file:
            mine = file.readline().split()
    except OSError:
        mine = []
    return {
        "now": time.time(),
        "zone": show.get("Timezone", ""),
        "synced": show.get("NTPSynchronized") == "yes",
        "server_name": sync.get("ServerName", ""),
        "server_address": sync.get("ServerAddress", ""),
        "servers": mine,
        "network_servers": sync.get("LinkNTPServers", "").split(),
        "default_servers": sync.get("FallbackNTPServers", "").split(),
    }


async def _os_id() -> str:
    try:
        with open("/usr/lib/os-release") as file:
            for line in file:
                if line.startswith("ID="):
                    return line[3:].strip().strip('"') or "system"
    except OSError:
        pass
    return "system"


def setup(app: web.Application) -> None:
    routes = web.RouteTableDef()

    if os.access("/usr/libexec/rm10/hevc/moonlight", os.X_OK):
        async def moonlight(action: str) -> web.Response:
            if action.startswith("video."):
                raw = await _out("sudo", "-n", SYS, "moonlight", action, timeout=150)
            else:
                raw = await _out("sudo", "-n", SYS, "moonlight", action)
            data = json.loads(raw)
            return web.json_response(data, headers={"Cache-Control": "no-store"})

        @routes.get(f"{BASE}/moonlight")
        async def get_moonlight(_: web.Request) -> web.Response:
            return await moonlight("status")

        @routes.post(f"{BASE}/moonlight")
        async def set_moonlight(request: web.Request) -> web.Response:
            data = await body_of(request)
            if set(data) == {"action","video"} and data["action"] == "video":
                q = data["video"]
                keys = ["adaptive","cap","boost","aux","idle","repeat","wait"]
                if (not isinstance(q,dict) or set(q) != {"resolution", *keys} or
                        q["resolution"] not in ("2304x1440","1920x1200","2560x1440","1920x1080","3440x1440") or
                        not all(type(q[k]) is int and 0 <= q[k] <= 10000 for k in keys)):
                    raise BadRequest("Invalid video settings")
                return await moonlight("video."+q["resolution"]+"."+".".join(str(q[k]) for k in keys))
            if set(data) != {"action"} or data["action"] not in (
                "enable", "disable", "normal", "dvbm", "retry"
            ):
                raise BadRequest("Invalid Moonlight action")
            return await moonlight(data["action"])

    @routes.get(f"{BASE}/state")
    async def get_state(_: web.Request) -> web.Response:
        firmware = json.loads(await _out("sudo", "-n", SYS, "firmware"))
        return web.json_response({"firmware": firmware, "time": await _time()})

    @routes.post(f"{BASE}/ntp")
    async def post_ntp(request: web.Request) -> web.Response:
        await run_helper(NET, "ntp", *servers_of(await body_of(request)))
        return web.json_response({"time": await _time()})

    @routes.get(f"{BASE}/logs")
    async def get_logs(_: web.Request) -> web.Response:
        data = await _out("sudo", "-n", SYS, "logs", timeout=120)
        name = f"{await _os_id()}-logs-{time.strftime('%Y%m%d-%H%M')}.tar.gz"
        return web.Response(body=data, content_type="application/gzip",
                            headers={"Content-Disposition": f'attachment; filename="{name}"'})

    for (path, cmd) in (("restart", "restart"), ("rollback", "rollback"), ("factory-reset", "factory-reset")):
        async def post(request: web.Request, cmd: str = cmd) -> web.Response:
            await body_of(request)
            await run_helper(SYS, cmd)
            return web.json_response({})
        routes.post(f"{BASE}/{path}")(post)

    app.add_routes(routes)
