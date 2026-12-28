# SPDX-License-Identifier: GPL-3.0-or-later
import base64
import json
import os
import select
import shutil
import socket
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path


def read(p):
    assert select.select([p.stdout], [], [], 10)[0], "timeout"
    raw = p.stdout.readline()
    assert raw, ("EOF", p.poll())
    return json.loads(raw)


def write(p, obj):
    p.stdin.write((json.dumps(obj, ensure_ascii=False) + "\n").encode())
    p.stdin.flush()


def ctrl(message):
    host.stdin.write((message + "\n").encode())
    host.stdin.flush()
    return read(host)


def rpc(client, method, params):
    global serial
    serial += 1
    write(client, {"jsonrpc": "2.0", "id": serial, "method": method, "params": params})
    ans = read(client)
    assert ans["id"] == serial, ans.get("error")
    return ans


def call(client, name, **params):
    result = rpc(client, "tools/call", {"name": "prizma_" + name, "arguments": params})
    assert "result" in result, result.get("error")
    res = result["result"]
    status = json.loads(res["content"][0]["text"])
    assert (
        type(res["isError"]) is bool
        and type(status["ok"]) is bool
        and res["isError"] != status["ok"]
    )
    if len(res["content"]) > 1:
        status["picture"] = res["content"][1]
    return status


def start(path=None):
    proc = sp.Popen([path or helper], stdin=sp.PIPE, stdout=sp.PIPE, env=env)
    clients.append(proc)
    init = rpc(
        proc,
        "initialize",
        {
            "protocolVersion": "2025-11-25",
            "clientInfo": {"name": "fixture", "version": "1"},
            "capabilities": {},
        },
    )
    assert init["result"]["protocolVersion"] == "2025-11-25"
    write(proc, {"jsonrpc": "2.0", "method": "notifications/initialized"})
    return proc


def wait_state(client, state):
    end = time.monotonic() + 3
    while True:
        actual = call(client, "status")
        if actual["state"] == state:
            return actual
        assert time.monotonic() < end, (actual, state)
        time.sleep(0.05)


serial = 0
clients = []
bundle = Path(sys.argv[1])
helper = bundle / "Contents/Helpers/prizma-mcp"
with tempfile.TemporaryDirectory() as directory:
    env = dict(os.environ, PZ_TEST_ROOT=directory)
    host = sp.Popen(
        [bundle / "Contents/MacOS/Prizma"], stdin=sp.PIPE, stdout=sp.PIPE, env=env
    )
    try:
        assert read(host)["ready"]
        c = start()
        other = start()

        def frame():
            item = call(c, "capture")
            assert item["state"] == "frame", item.get("state")
            assert (
                item["width"] == 1920
                and item["height"] == 1080
                and item["origin"] == "top_left"
            )
            assert (
                item["picture"]["type"] == "image"
                and item["picture"]["mimeType"] == "image/jpeg"
            )
            return item

        def do(name, **args):
            return call(c, name, frame_id=frame()["frame_id"], **args)

        def grant(mode):
            assert ctrl("arm")["state"] == 1
            req = call(c, "request_access", mode=mode)
            assert req["ok"] and req["state"] == "pending" and len(req["code"]) == 6
            ans = ctrl("yes")
            assert req["code"] == ans["code"]
            assert call(c, "status")["state"] == mode

        def bad(name, **args):
            err = rpc(c, "tools/call", {"name": "prizma_" + name, "arguments": args})
            assert err["error"]["code"] == -32602, err

        def batch(name, **args):
            global serial
            serial += 1
            write(
                c,
                {
                    "jsonrpc": "2.0",
                    "id": serial,
                    "method": "tools/call",
                    "params": {"name": "prizma_" + name, "arguments": args},
                },
            )
            return serial

        def read_result(ident):
            ans = read(c)
            assert ans["id"] == ident
            return json.loads(ans["result"]["content"][0]["text"])

        def cancel(ident):
            write(
                c,
                {
                    "jsonrpc": "2.0",
                    "method": "notifications/cancelled",
                    "params": {"requestId": ident},
                },
            )

        def events():
            return ctrl("read")["events"]

        # Protocol compatibility, bounded framing and strict schemas.
        assert len(rpc(c, "tools/list", {})["result"]["tools"]) == 11
        assert rpc(c, "resources/list", {})["error"]["code"] == -32601
        assert rpc(c, "ping", {})["result"] == {}
        assert rpc(c, "initialize", {})["error"]["code"] == -32602
        c.stdin.write(b"not-json\n")
        c.stdin.flush()
        assert read(c)["error"]["code"] == -32700
        c.stdin.write(b"z" * 65540 + b"\n")
        c.stdin.flush()
        assert read(c)["error"]["code"] == -32600
        assert call(c, "status")["state"] == "off"
        assert not call(c, "capture")["ok"]
        modern = sp.Popen([helper], stdin=sp.PIPE, stdout=sp.PIPE, env=env)
        clients.append(modern)
        metadata = {
            "io.modelcontextprotocol/protocolVersion": "2026-07-28",
            "io.modelcontextprotocol/clientCapabilities": {},
            "io.modelcontextprotocol/clientInfo": {"name": "probe", "version": "1"},
        }
        ret = rpc(modern, "server/discover", {"_meta": metadata})["result"]
        assert (
            ret["supportedVersions"] == ["2026-07-28"]
            and ret["resultType"] == "complete"
        )
        ret = rpc(modern, "tools/list", {"_meta": metadata})["result"]
        assert len(ret["tools"]) == 11 and ret["resultType"] == "complete"
        metadata["io.modelcontextprotocol/protocolVersion"] = "2099-01-01"
        assert rpc(modern, "tools/list", {"_meta": metadata})["error"]["code"] == -32022
        print(
            "Legacy and per-request MCP, invalid RPC, oversized input and permission-off passed"
        )
        ctrl("arm")
        assert (Path(directory) / "session.sock").stat().st_mode & 0o777 == 0o600
        assert call(c, "status")["state"] == "waiting"
        ctrl("second")
        # A second app cannot unlink the live endpoint. Neither an arbitrary
        # process nor a copied helper from another bundle can request access.
        fake = Path(directory) / "copy/Contents/Helpers/prizma-mcp"
        fake.parent.mkdir(parents=True)
        shutil.copy2(helper, fake)
        untrusted = start(fake)
        assert not call(untrusted, "request_access", mode="view")["ok"]
        raw = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        raw.settimeout(3)
        raw.connect(str(Path(directory) / "session.sock"))
        try:
            assert not raw.recv(128)
        except ConnectionResetError:
            pass
        raw.close()
        assert ctrl("read")["state"] == 1
        assert not call(c, "capture")["ok"]
        ctrl("deny_input")
        assert call(c, "request_access", mode="control")["state"] == "view_only"
        assert call(c, "request_access", mode="view")["state"] == "pending"
        assert not call(c, "capture")["ok"]
        assert call(other, "status")["state"] == "another_agent"
        assert call(other, "release")["state"] == "another_agent"
        ctrl("no")
        assert call(c, "status")["state"] == "off"
        assert not (Path(directory) / "session.sock").exists()
        grant("view")
        snapshot = frame()
        raw = base64.b64decode(snapshot["picture"]["data"], validate=True)
        assert raw.startswith(b"\xff\xd8") and raw.endswith(b"\xff\xd9")
        if shutil.which("ffmpeg"):
            rgb = sp.run(
                [
                    "ffmpeg",
                    "-v",
                    "error",
                    "-i",
                    "pipe:0",
                    "-frames:v",
                    "1",
                    "-pix_fmt",
                    "rgb24",
                    "-f",
                    "rawvideo",
                    "pipe:1",
                ],
                input=raw,
                stdout=sp.PIPE,
                check=True,
            ).stdout
            assert len(rgb) == 1920 * 1080 * 3
            for x, y, expected in [
                (10, 10, (255, 0, 0)),
                (1910, 10, (0, 255, 0)),
                (10, 1070, (0, 0, 255)),
                (1910, 1070, (255, 255, 255)),
            ]:
                begin = (y * 1920 + x) * 3
                assert (
                    max(abs(a - b) for a, b in zip(expected, rgb[begin : begin + 3]))
                    < 8
                )
        assert (
            call(c, "key", key="A", modifiers=[], frame_id=snapshot["frame_id"])[
                "state"
            ]
            == "view_only"
        )
        assert call(c, "request_access", mode="control")["state"] == "view"
        assert events() == []
        assert call(c, "release")["state"] == "released"
        print(
            "Private endpoint, wrong peer, denial, ownership, read-only frame and image orientation passed"
        )
        def lookup(fid, query):
            return call(c, "find_text", frame_id=fid, query=query)

        assert lookup("0" * 36, "Open")["state"] == "off"
        grant("view")
        ctrl("deny_input")
        ctrl("labels")
        assert lookup("0" * 36, "Open")["state"] == "fresh_frame_required"
        fid = frame()["frame_id"]
        for invalid in ["", "a", " " * 10, "a" * 81, "one\ntwo", "\ttext", 5, None]:
            bad("find_text", frame_id=fid, query=invalid)
        bad("find_text", query="Open")
        bad("find_text", frame_id=fid, query="Open", click=True)
        assert call(other, "find_text", frame_id=fid, query="Open")["state"] == "another_agent"
        before = ctrl("read")
        assert before["cached"]
        ctrl("global_change")
        for query, left, top in [("OPEN", 140, 144), ("сохранить", 1300, 829)]:
            result = lookup(fid, query)
            assert result["state"] == "matches" and result["frame_id"] == fid, result
            assert result["origin"] == "top_left" and "picture" not in result
            assert not result["truncated"] and len(result["matches"]) == 1, result
            hit = result["matches"][0]
            assert set(hit) == {"left", "top", "x", "y", "width", "height"}
            assert abs(hit["left"] - left) <= 15 and abs(hit["top"] - top) <= 15, hit
            assert hit["left"] <= hit["x"] < hit["left"] + hit["width"] <= 1920
            assert hit["top"] <= hit["y"] < hit["top"] + hit["height"] <= 1080
            assert query.casefold() not in json.dumps(result, ensure_ascii=False).casefold()
            print("Matched synthetic label at", hit)
        assert lookup(fid, "No such label")["state"] == "not_found"
        assert lookup(fid, "Reop")["state"] == "not_found"
        assert len(lookup(fid, "Settings")["matches"]) == 2
        many = lookup(fid, "Archive")
        assert many["truncated"] and len(many["matches"]) == 12
        assert lookup(fid, "   Open   ")["state"] == "matches"
        assert ctrl("read")["frames"] == before["frames"]
        assert call(c, "move", frame_id=fid, x=1, y=1)["state"] == "view_only"
        assert events() == []
        assert not ctrl("blur")["cached"]
        assert lookup(fid, "Open")["state"] == "paused"
        ctrl("focus")
        assert lookup(fid, "Open")["state"] == "fresh_frame_required"
        ctrl("labels")
        fid = frame()["frame_id"]
        ctrl("old_frame")
        assert lookup(fid, "Open")["state"] == "fresh_frame_required"
        assert not ctrl("read")["cached"]
        fid = frame()["frame_id"]
        assert call(c, "release")["state"] == "released"
        assert not ctrl("read")["cached"]
        assert lookup(fid, "Open")["state"] == "off"
        grant("control")
        ctrl("labels")
        old = frame()["frame_id"]
        fid = frame()["frame_id"]
        assert lookup(old, "Open")["state"] == "fresh_frame_required"
        hit = lookup(fid, "Open report")["matches"][0]
        x, y = hit["x"], hit["y"]
        assert 205 < x < 330 and 125 < y < 185, hit
        assert events() == []
        assert call(c, "move", frame_id=fid, x=x, y=y)["ok"]
        state = ctrl("read")
        assert state["events"] == [["move", x, y, 1920, 1080]] and not state["cached"]
        assert lookup(fid, "Open")["state"] == "fresh_frame_required"
        fid = frame()["frame_id"]
        ctrl("global_change")
        assert lookup(fid, "Open")["state"] == "matches"
        assert call(c, "move", frame_id=fid, x=x, y=y)["state"] == "scene_changed_capture_again"
        assert events() == []
        assert call(c, "release")["ok"]
        print("Vision, EN/RU, multiple labels, cached frame, no new capture, expiry and guarded mock targeting OK")
        grant("control")
        fid = frame()["frame_id"]
        assert call(other, "move", frame_id=fid, x=1, y=1)["state"] == "another_agent"
        for x in (-1, True, 1.5, "1", 9999, None):
            bad("move", frame_id=fid, x=x, y=1)
        bad("click", frame_id=fid, x=1, y=1, button="left", count=3)
        bad("move", frame_id=fid, x=1, y=1, unused=True)
        bad("scroll", frame_id=fid, x=1, y=1, steps=0)
        bad("key", frame_id=fid, key="Delete", modifiers=["ctrl", "alt"])
        for key in ("F1", "F7", "F12"):
            bad("key", frame_id=fid, key=key, modifiers=["ctrl", "alt"])
        bad("key", frame_id=fid, key="T", modifiers=["ctrl", "ctrl"])
        bad("type_text", frame_id=fid, text="secret-sample\n", layout="en")
        bad("type_text", frame_id=fid, text="x" * 241, layout="en")
        bad("shell", command="unused")
        assert call(c, "move", frame_id=fid, x=1920, y=1080)["state"] == "outside_image"
        assert events() == []
        assert call(c, "move", frame_id=fid, x=1919, y=1079)["ok"]
        assert (
            call(c, "move", frame_id=fid, x=1, y=1)["state"] == "fresh_frame_required"
        )
        assert events() == [["move", 1919, 1079, 1920, 1080]]
        assert do("click", x=5, y=16, button="left", count=2)["ok"]
        assert events() == [
            ["move", 5, 16, 1920, 1080],
            ["button", 1],
            ["button", -1],
            ["button", 1],
            ["button", -1],
        ]
        assert do("scroll", x=22, y=66, steps=-3)["ok"]
        assert events() == [["move", 22, 66, 1920, 1080], ["scroll", -360]]
        assert do("drag", x=1919, y=1079, to_x=0, to_y=0)["ok"]
        trail = events()
        assert len(trail) == 27 and trail[:2] == [
            ["move", 1919, 1079, 1920, 1080],
            ["button", 1],
        ]
        assert trail[-2:] == [["move", 0, 0, 1920, 1080], ["button", -1]]
        assert do("key", key="A", modifiers=["ctrl", "shift"])["ok"]
        assert [e[1] for e in events()] == [162, 160, 65, -65, -160, -162]
        assert do("type_text", text="Hi!", layout="en")["ok"]
        assert [e[1] for e in events()] == [
            160,
            72,
            -72,
            -160,
            73,
            -73,
            160,
            49,
            -49,
            -160,
        ]
        assert do("type_text", text="Яё", layout="ru")["ok"]
        assert [e[1] for e in events()] == [160, 90, -90, -160, 192, -192]
        assert (
            do("type_text", text="RUЯ", layout="en")["state"]
            == "unsupported_text_for_layout"
        )
        assert events() == []
        print(
            "Freshness, bounds, single-use frames, double click, drag, wheel, chords, EN and RU passed"
        )
        fid = frame()["frame_id"]
        ctrl("local_change")
        assert (
            call(c, "click", x=100, y=100, button="left", count=1, frame_id=fid)[
                "state"
            ]
            == "scene_changed_capture_again"
        )
        assert events() == []
        ctrl("reset_change")
        fid = frame()["frame_id"]
        ctrl("global_change")
        assert (
            call(c, "key", key="Enter", modifiers=[], frame_id=fid)["state"]
            == "scene_changed_capture_again"
        )
        assert events() == []
        ctrl("reset_change")
        fid = frame()["frame_id"]
        print("Changed HDMI and local click targets rejected without input")
        ctrl("old_frame")
        assert (
            call(c, "move", x=1, y=1, frame_id=fid)["state"] == "fresh_frame_required"
        )
        ctrl("stale")
        assert call(c, "capture")["state"] == "paused"
        ctrl("fresh")
        fid = frame()["frame_id"]
        ctrl("blur")
        assert not call(c, "capture")["ok"]
        ctrl("focus")
        assert (
            call(c, "key", key="Enter", modifiers=[], frame_id=fid)["state"]
            == "fresh_frame_required"
        )
        ctrl("slow")
        pending = batch("capture")
        time.sleep(0.08)
        ctrl("blur")
        assert read_result(pending)["state"] == "paused"
        ctrl("focus")
        ctrl("stop")
        grant("control")
        ctrl("fail_up")
        assert do("click", x=54, y=19, button="right", count=1)["ok"]
        assert events() == [["move", 54, 19, 1920, 1080], ["button", 3], ["button", -3]]
        ctrl("fail_key")
        assert do("key", key="K", modifiers=["ctrl"])["state"] == "input_rejected"
        assert [e[1] for e in events()] == [162, -162]
        assert call(c, "status")["state"] == "off"
        grant("control")
        ctrl("fail_point")
        assert (
            do("click", x=1, y=1, button="left", count=1)["state"] == "input_rejected"
        )
        assert events() == []
        grant("control")
        fid = frame()["frame_id"]
        op = batch("drag", frame_id=fid, x=100, y=40, to_x=900, to_y=860)
        time.sleep(0.10)
        cancel(op)
        time.sleep(0.12)
        trail = events()
        assert (
            trail[1] == ["button", 1]
            and trail[-1] == ["button", -1]
            and len(trail) < 26
        )
        assert call(c, "status")["state"] == "control"
        assert ctrl("read")["neutral"]
        fid = frame()["frame_id"]
        op = batch("type_text", frame_id=fid, text="x" * 80, layout="en")
        time.sleep(0.12)
        release = batch("release")
        assert not read_result(op)["ok"]
        assert read_result(release)["state"] == "released"
        trail = events()
        assert 0 < len(trail) < 160 and len(trail) % 2 == 0
        time.sleep(0.10)
        assert events() == []
        print(
            "Lost focus, stalled video, cancelled capture, key/button failures and interruption passed"
        )
        for cmd in ("resize", "expire", "deny_input", "busy"):
            grant("control")
            ctrl(cmd)
            assert call(c, "status")["state"] == "off"
            assert not (Path(directory) / "session.sock").exists()
        grant("control")
        fid = frame()["frame_id"]
        op = batch("drag", frame_id=fid, x=9, y=10, to_x=510, to_y=660)
        time.sleep(0.09)
        c.kill()
        c.wait(timeout=2)
        time.sleep(0.45)
        proof = ctrl("read")
        assert (
            proof["state"] == 0
            and proof["neutral"]
            and proof["events"][-1] == ["button", -1]
        )
        assert call(other, "status")["state"] == "off"
        assert not (Path(directory) / "session.sock").exists()
        print(
            "Resize, expiry, revoked forwarding, disconnect and client crash all stopped access"
        )
    finally:
        for p in clients:
            p.stdin.close()
            p.wait(timeout=5)
        if host.poll() is None:
            host.stdin.close()
            host.wait(timeout=5)
