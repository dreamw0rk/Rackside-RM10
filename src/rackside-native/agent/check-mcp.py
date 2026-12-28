# SPDX-License-Identifier: GPL-3.0-or-later
"""Smoke-test only the MCP handshake, tool catalog and nonvisual status."""

import json
import subprocess as sp
import sys
from pathlib import Path


def check(app):
    helper = app / "Contents/Helpers/prizma-mcp"
    if not helper.is_file():
        raise SystemExit("Не найден помощник в комплекте Prizma Daily.app.")
    sp.run(["codesign", "--verify", "--deep", "--strict", app], check=True)
    packets = [
        {
            "jsonrpc": "2.0",
            "id": 1,
            "method": "initialize",
            "params": {
                "protocolVersion": "2025-11-25",
                "clientInfo": {"name": "prizma-local-check", "version": "1"},
                "capabilities": {},
            },
        },
        {"jsonrpc": "2.0", "method": "notifications/initialized"},
        {"jsonrpc": "2.0", "id": 2, "method": "tools/list", "params": {}},
        {
            "jsonrpc": "2.0",
            "id": 3,
            "method": "tools/call",
            "params": {"name": "prizma_status", "arguments": {}},
        },
    ]
    result = sp.run(
        [helper],
        input=b"".join(json.dumps(item).encode() + b"\n" for item in packets),
        stdout=sp.PIPE,
        check=True,
        timeout=18,
    )
    frames = [json.loads(line) for line in result.stdout.splitlines()]
    if [r.get("id") for r in frames] != [1, 2, 3] or any(
        "result" not in r for r in frames
    ):
        raise SystemExit("Неверный ответ MCP.")
    server = frames[0]["result"]["serverInfo"]
    tools = {v["name"] for v in frames[1]["result"]["tools"]}
    status = json.loads(frames[2]["result"]["content"][0]["text"])
    expected = {
        "prizma_" + key
        for key in (
            "status",
            "request_access",
            "capture",
            "find_text",
            "move",
            "click",
            "drag",
            "scroll",
            "key",
            "type_text",
            "release",
        )
    }
    if server["name"] != "prizma" or tools != expected:
        raise SystemExit("Состав команд отличается от ожидаемого.")
    print("Prizma MCP", server["version"], "·", len(tools), "команд ·", status["state"])
    print("Кадры и доступ к клавиатуре не запрашивались.")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit('python3 -IB check-mcp.py "Prizma Daily.app"')
    check(Path(sys.argv[1]).resolve())
