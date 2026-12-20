#!/usr/bin/python3 -I
"""Opt-in root control helper for RM10 in-band board actions over Unix socket.

Verifies SO_PEERCRED uid == kvmd and accepts only the same strictly validated
commands as the existing web/SSH control path.
"""
import os
from pathlib import Path
import pwd
import re
import socket
import struct
import subprocess as sp
import sys

SOCK_PATH = Path("/run/rm10-hevc/ctl.sock")
MOONLIGHT = "/usr/libexec/rm10/hevc/moonlight"
SIZES = ("2304x1440", "1920x1200", "2560x1440", "1920x1080", "3440x1440")
VIDEO_RE = re.compile(
    r"^video\.(" + "|".join(re.escape(s) for s in SIZES) + r")(?:\.(\d{1,5})){7}$"
)


def validate_command(raw: str):
    cmd = raw.strip()
    if cmd in ("status", "start444", "start444wide"):
        return cmd
    m = VIDEO_RE.fullmatch(cmd)
    if not m:
        return None
    fields = cmd.split(".")[2:]
    if len(fields) != 7 or any(int(f) > 10000 for f in fields):
        return None
    return cmd


def peer_uid(conn: socket.socket):
    data = conn.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, struct.calcsize("3i"))
    _pid, uid, _gid = struct.unpack("3i", data)
    return uid


def run_command(cmd: str):
    if cmd in ("start444", "start444wide"):
        unit = "rm10-rgb-wide.service" if cmd == "start444wide" else "rm10-rgb.service"
        res = sp.run(
            ["/usr/bin/systemctl", "start", unit],
            capture_output=True,
            text=True,
            timeout=125,
        )
        if res.returncode == 0:
            return 200, '{"started":true}'
        err = (res.stderr or res.stdout or "rgb start failed").strip().splitlines()[-1]
        return 500, err[:240]
    timeout = 12 if cmd == "status" else 150
    res = sp.run(
        [MOONLIGHT, "web", cmd],
        capture_output=True,
        text=True,
        timeout=timeout,
    )
    if res.returncode == 0:
        body = (res.stdout or "{}").strip().replace("\n", " ")
        return 200, body
    err = (res.stderr or res.stdout or "command failed").strip().splitlines()[-1]
    return (409 if res.returncode == 2 else 500), err[:240]


def handle_connection(conn: socket.socket, allowed_uid: int):
    try:
        conn.settimeout(5.0)
        if peer_uid(conn) != allowed_uid:
            conn.sendall(b"403 forbidden\n")
            return
        buf = b""
        while b"\n" not in buf and len(buf) < 256:
            chunk = conn.recv(256 - len(buf))
            if not chunk:
                break
            buf += chunk
        cmd = validate_command(buf.decode("ascii", "ignore"))
        if not cmd:
            conn.sendall(b"400 invalid command\n")
            return
        code, body = run_command(cmd)
        conn.sendall(f"{code} {body}\n".encode("utf-8", "replace"))
    except sp.TimeoutExpired:
        conn.sendall(b"504 timeout\n")
    except OSError:
        pass
    finally:
        conn.close()


def listen_socket() -> socket.socket:
    if os.environ.get("LISTEN_FDS") == "1" and int(os.environ.get("LISTEN_PID", "0")) == os.getpid():
        sock = socket.fromfd(3, socket.AF_UNIX, socket.SOCK_STREAM)
        sock.setblocking(True)
        return sock
    SOCK_PATH.parent.mkdir(mode=0o755, parents=True, exist_ok=True)
    SOCK_PATH.unlink(missing_ok=True)
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.bind(str(SOCK_PATH))
    os.chown(SOCK_PATH, 0, pwd.getpwnam("kvmd").pw_gid)
    os.chmod(SOCK_PATH, 0o660)
    sock.listen(4)
    return sock


def main():
    allowed_uid = pwd.getpwnam("kvmd").pw_uid
    server = listen_socket()
    try:
        while True:
            conn, _ = server.accept()
            handle_connection(conn, allowed_uid)
    finally:
        server.close()


if __name__ == "__main__":
    sys.exit(main())
