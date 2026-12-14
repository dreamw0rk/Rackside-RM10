"""Install a private one-peer server in /run. No flash writes or permanent services."""

import argparse
import getpass
import shlex
import struct
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parent


def remote():
    import hashlib
    import os
    import pwd
    import shutil
    import struct
    import subprocess
    import sys
    import time
    from pathlib import Path

    a = Path("/run/rm10-moonlight")
    b = a / "state"
    cap = Path("/run/rm10-direct-hybrid/media/ustreamer")
    old = a / "original"
    unit = "rm10-moonlight"
    ws = "rm10-compare"
    demand = "rm10-ml-demand"
    peer, _, ip, _ = os.environ["SSH_CONNECTION"].split()
    user = pwd.getpwnam("kvmd")
    cmd = sys.argv[1]

    def run(*args, check=True):
        return subprocess.run(args, check=check, stdout=subprocess.DEVNULL).returncode

    def blob():
        n = struct.unpack("<I", sys.stdin.buffer.read(4))[0]
        data = sys.stdin.buffer.read(n)
        if len(data) != n or n > 16 << 20:
            raise ValueError("size")
        return data

    def owned(name, data):
        path = b / name
        # Atomic writes into the private user-owned state directory as that user.
        pid = os.fork()
        if not pid:
            os.setgroups([])
            os.setgid(user.pw_gid)
            os.setuid(user.pw_uid)
            try:
                import tempfile

                with tempfile.NamedTemporaryFile(dir=b, delete=False) as tmp:
                    tmp.write(data)
                os.replace(tmp.name, path)
                os._exit(0)
            except Exception:
                os._exit(1)
        if os.waitpid(pid, 0)[1]:
            raise RuntimeError("state update failed")

    def stop(name):
        if not run("systemctl", "is-active", "--quiet", name, check=False):
            run("systemctl", "stop", name)

    def service(name, *args):
        run(
            "systemd-run",
            "--collect",
            "--quiet",
            "--unit=" + name,
            "--uid=kvmd",
            "--gid=kvmd",
            "--working-directory=" + str(b),
            "-p",
            "UMask=0077",
            "-p",
            "NoNewPrivileges=yes",
            "-p",
            "ProtectSystem=strict",
            "-p",
            "ReadWritePaths=" + str(b) + " /dev/shm",
            "-p",
            "PrivateTmp=true",
            "-p",
            "ProtectHome=true",
            "-p",
            "RuntimeMaxSec=" + ("1800" if name == ws or cmd == "bench" else "28800"),
            "-E",
            "HOME=" + str(b),
            "-E",
            "RM10_BIND=" + ip,
            "-E",
            "RM10_PEER=" + peer,
            "-E",
            "RM10_SOURCE=" + ("pattern" if cmd == "bench" else "hdmi"),
            *args,
        )

    def switch(src):
        tmp = cap.parent / ".moonlight.new"
        tmp.unlink(missing_ok=True)
        shutil.copy2(src, tmp)
        os.replace(tmp, cap)
        run("systemctl", "restart", "kvmd", "kvmd-media")
        time.sleep(1.2)
        run("systemctl", "is-active", "--quiet", "kvmd", "kvmd-media")

    if cmd == "pin":
        pin = blob()
        if len(pin) != 4 or not pin.isdigit():
            raise ValueError("PIN")
        owned("pin", pin)
        return
    if cmd == "stop":
        stop(ws)
        stop(unit)
        stop(demand)
        if old.exists():
            if cap.read_bytes() == (a / "ustreamer").read_bytes():
                switch(old)
            elif cap.read_bytes() != old.read_bytes():
                raise RuntimeError("Capture changed externally")
            old.unlink()
        print("Stopped. Hybrid restored.")
        return
    if cmd == "status":
        for name in (unit, ws, demand, "kvmd", "kvmd-media"):
            print(
                name, run("systemctl", "is-active", "--quiet", name, check=False) == 0
            )
        return
    if (
        cmd == "live"
        and not old.exists()
        and hashlib.sha256(cap.read_bytes()).hexdigest()
        != "b95b5e0be4635ee1c5e404b39a8570ea4bd31b98ffa250d3f360e5b8a229b23b"
    ):
        raise RuntimeError("Expected Hybrid 2.1.2 RAM bundle")
    a.mkdir(mode=0o755, exist_ok=True)
    if not b.exists():
        b.mkdir(mode=0o700)
        os.chown(b, user.pw_uid, user.pw_gid)
    if old.exists() and cap.read_bytes() not in (
        old.read_bytes(),
        (a / "ustreamer").read_bytes(),
    ):
        raise RuntimeError("Capture changed externally")
    if old.exists() and cmd == "bench":
        raise RuntimeError(
            "Stop the HDMI deployment before running the synthetic bench"
        )
    bridge = a / "mouse"
    bridge.mkdir(mode=0o750, exist_ok=True)
    os.chown(bridge, 0, user.pw_gid)
    bridge.chmod(0o750)
    b.chmod(0o710)
    stop(ws)
    stop(unit)
    stop(demand)
    for name in ("source.py", "demand.py", "rm10-moonlight", "ustreamer"):
        path = a / name
        path.write_bytes(blob())
        path.chmod(0o755 if name != "source.py" else 0o644)
    # Code runs as kvmd; source and binary always come from the root-owned directory.
    if cmd == "bench":
        for name in (
            "pattern.py",
            "ws.py",
            "native.py",
            "pipeline.so",
            "draw.so",
            "bench.crt",
            "bench.key",
            "token",
        ):
            owned(name, blob())
        service(ws, "/usr/bin/python3", "-I", "-B", str(b / "ws.py"))
    else:
        if not old.exists():
            shutil.copy2(cap, old)
    try:
        if cmd == "live" and cap.read_bytes() != (a / "ustreamer").read_bytes():
            switch(a / "ustreamer")
        if cmd == "live":
            run(
                "systemd-run",
                "--collect",
                "--quiet",
                "--unit=" + demand,
                "--gid=kvmd",
                "-p",
                "ReadWritePaths=" + str(bridge),
                "-p",
                "UMask=0117",
                "-p",
                "CapabilityBoundingSet=",
                "-p",
                "SupplementaryGroups=kvmd",
                "-p",
                "NoNewPrivileges=yes",
                "-p",
                "PrivateNetwork=yes",
                "-p",
                "ProtectSystem=strict",
                "-p",
                "PrivateDevices=yes",
                "-p",
                "ProtectHome=true",
                "-p",
                "RuntimeMaxSec=28800",
                "/usr/bin/python3",
                "-I",
                "-B",
                str(a / "demand.py"),
            )
        service(unit, str(a / "rm10-moonlight"))
        time.sleep(1.6)
        run("systemctl", "is-active", "--quiet", unit)
        run("systemctl", "is-active", "--quiet", ws if cmd == "bench" else demand)
    except Exception:
        stop(unit)
        stop(ws)
        stop(demand)
        if cmd == "live" and old.exists():
            switch(old)
        raise
    print("Started", cmd)


def main():
    import inspect

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("action", choices=["bench", "live", "pin", "stop", "status"])
    p.add_argument("host")
    p.add_argument("--known-hosts", required=True)
    p.add_argument("--identity", required=True)
    args = p.parse_args()
    data = []
    if args.action in ("bench", "live"):
        data = [
            (root / f).read_bytes()
            for f in (
                "source.py",
                "demand.py",
                "build/rm10-moonlight",
                "build/native/ustreamer",
            )
        ]
        if args.action == "bench":
            data.extend(
                (root / f).read_bytes()
                for f in (
                    "test/pattern.py",
                    "test/ws.py",
                    "../direct-hybrid/tests/native.py",
                    "../direct-hybrid/build/native/pipeline.so",
                    "build/draw.so",
                    "build/private/bench.crt",
                    "build/private/bench.key",
                    "build/private/token",
                )
            )
    if args.action == "pin":
        data = [
            (getpass.getpass("Moonlight PIN: ") if sys.stdin.isatty() else input())
            .strip()
            .encode()
        ]
    cmd = [
        "ssh",
        "-T",
        "-oBatchMode=yes",
        "-oClearAllForwardings=yes",
        "-oForwardAgent=no",
        "-oIdentitiesOnly=yes",
        "-oStrictHostKeyChecking=yes",
        "-oUserKnownHostsFile=" + args.known_hosts,
        "-i",
        args.identity,
        "--",
        "root@" + args.host,
        shlex.join(
            [
                "python3",
                "-I",
                "-B",
                "-c",
                inspect.getsource(remote) + "\nremote()",
                args.action,
            ]
        ),
    ]
    raise SystemExit(
        subprocess.run(
            cmd, input=b"".join(struct.pack("<I", len(item)) + item for item in data)
        ).returncode
    )


if __name__ == "__main__":
    main()
