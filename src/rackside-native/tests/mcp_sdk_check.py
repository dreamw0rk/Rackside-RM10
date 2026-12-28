# SPDX-License-Identifier: GPL-3.0-or-later
"""Optional Python MCP SDK interoperability test with a synthetic host only."""

import asyncio
import base64
import json
import os
import subprocess as sp
import sys
import tempfile
from importlib.metadata import version
from pathlib import Path

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client


async def test(app, directory):
    env = {"PZ_TEST_ROOT": directory}
    helper = app / "Contents/Helpers/prizma-mcp"
    host = await asyncio.create_subprocess_exec(
        app / "Contents/MacOS/Prizma",
        stdin=sp.PIPE,
        stdout=sp.PIPE,
        env={**os.environ, **env},
    )

    async def cmd(name):
        if name:
            host.stdin.write((name + "\n").encode())
            await host.stdin.drain()
        return json.loads(await host.stdout.readline())

    try:
        assert (await cmd(None))["ready"]
        params = StdioServerParameters(command=str(helper), env=env)
        async with (
            stdio_client(params) as (rx, tx),
            ClientSession(rx, tx) as client,
        ):
            info = await client.initialize()
            assert info.serverInfo.name == "prizma"
            catalog = await client.list_tools()
            assert len(catalog.tools) == 11

            async def invoke(name, **args):
                r = await client.call_tool("prizma_" + name, args)
                payload = json.loads(r.content[0].text)
                assert payload["ok"] != r.isError
                return payload, r.content

            assert (await invoke("status"))[0]["state"] == "off"
            denied, parts = await invoke("capture")
            assert not denied["ok"] and len(parts) == 1
            await cmd("arm")
            pending, _ = await invoke("request_access", mode="control")
            assert pending["state"] == "pending"
            assert pending["code"] == (await cmd("yes"))["code"]
            await cmd("labels")
            picture, parts = await invoke("capture")
            assert picture["state"] == "frame" and parts[1].mimeType == "image/jpeg"
            assert base64.b64decode(parts[1].data, validate=True)[:2] == b"\xff\xd8"
            found, parts = await invoke("find_text", query="Сохранить", frame_id=picture["frame_id"])
            assert found["state"] == "matches" and len(parts) == 1 and len(found["matches"]) == 1
            assert (await cmd("read"))["events"] == []
            event = await invoke(
                "click",
                x=300,
                y=500,
                button="left",
                count=1,
                frame_id=picture["frame_id"],
            )
            assert event[0]["state"] == "queued"
            assert (await cmd("read"))["events"] == [
                ["move", 300, 500, 1920, 1080],
                ["button", 1],
                ["button", -1],
            ]
            assert (await invoke("release"))[0]["state"] == "released"
            assert (await invoke("status"))[0]["state"] == "off"
            print(
                "Python MCP SDK",
                version("mcp"),
                "version",
                info.protocolVersion,
                "status, 11 tools, denial, approval, frame, text location, simulated click and release OK",
            )
    finally:
        host.stdin.close()
        await asyncio.wait_for(host.wait(), timeout=5)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        asyncio.run(asyncio.wait_for(test(Path(sys.argv[1]), tmp), timeout=20))
