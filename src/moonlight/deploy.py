"""Install a private one-peer server in /run. No flash writes or permanent services."""

import argparse
import getpass
import shlex
import struct
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parent


def remote(installed=None, local_pin=None):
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
    if installed is not None:
        if cmd not in ("live", "status", "stop", "pin") or old.exists():
            raise RuntimeError("Incompatible service or RAM deployment")
        cap = Path("/usr/bin/ustreamer")
        if cmd == "live" and (b / "hdmi.lease").exists():
            raise RuntimeError("Close the existing viewer first")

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

    if cmd in ("qhd", "mac", "wuxga", "edid-default"):
        # A dedicated volatile override. Never replace another HDMI configuration.
        import re

        hdmi = "lt86102d.service"
        drop = Path("/run/systemd/system/lt86102d.service.d/70-rm10-qhd.conf")
        root = Path("/run/rm10-qhd")
        profiles = {
            "qhd": ("lt86102d", "Q", "2560", "1440"),
            "mac": ("lt86102d-mac", "M", "2304", "1440"),
            "wuxga": ("lt86102d-wuxga", "W", "1920", "1200"),
        }
        profile = profiles.get(cmd, profiles["qhd"])
        program = root / profile[0]
        args = " -p /userdata/system/kvmd/privacy -w /run/kvmd/ustreamer.sock"

        def settings(spec):
            return (
                f"[Service]\nExecStart=\nExecStart={root / spec[0]} -{spec[1]}{args}\n"
            )

        config = settings(profile)
        initial = drop.read_text() if drop.exists() else None
        guard = "rm10-qhd-rollback"
        if initial and initial not in [settings(p) for p in profiles.values()]:
            raise RuntimeError("Unexpected EDID override")

        def restore():
            if initial and cmd != "edid-default":
                drop.write_text(initial)
            else:
                drop.unlink(missing_ok=True)
            run("systemctl", "daemon-reload")
            run("systemctl", "restart", hdmi)

        if cmd == "edid-default":
            if drop.exists():
                restore()
            stop(guard + ".timer")
            print("Stock HDMI policy")
            return
        if initial == config:
            print("Selected HDMI policy already installed")
            return
        if (
            Path("/sys/bus/i2c/devices/3-0038/hdmi_out").read_text().strip()
            != "disconnected"
        ):
            raise RuntimeError("Requires disconnected loop-out")
        overrides = (
            subprocess.check_output(
                ["systemctl", "show", hdmi, "-p", "DropInPaths", "--value"]
            )
            .decode()
            .split()
        )
        if any(override != str(drop) for override in overrides):
            raise RuntimeError("Existing HDMI customisation")
        service_file = Path("/usr/lib/systemd/system/lt86102d.service")
        if (
            "ExecStart=/usr/sbin/lt86102d" + args
            not in service_file.read_text().splitlines()
        ):
            raise RuntimeError("Unexpected HDMI service")
        run("systemctl", "is-active", "--quiet", hdmi)
        payload = blob()
        if payload[:4] != b"\x7fELF" or len(payload) > 2**20:
            raise ValueError("HDMI executable")
        program.parent.mkdir(mode=0o755, exist_ok=True)
        pending = root / "lt86102d.new"
        pending.write_bytes(payload)
        pending.chmod(0o755)
        os.replace(pending, program)
        rollback = root / "previous.conf"
        if initial:
            rollback.write_text(initial)
        undo = f"cp {rollback} {drop}" if initial else f"unlink {drop}"
        drop.parent.mkdir(mode=0o755, parents=True, exist_ok=True)
        # This guard also survives a lost SSH connection or interrupted deployer.
        run(
            "systemd-run",
            "--collect",
            "--quiet",
            "--unit=" + guard,
            "--on-active=55s",
            "--timer-property=AccuracySec=1s",
            "/bin/sh",
            "-ec",
            f"test -f {drop} || exit 0; {undo}; systemctl daemon-reload; systemctl restart {hdmi}",
        )
        try:
            drop.write_text(config)
            run("systemctl", "daemon-reload")
            run("systemctl", "restart", hdmi)
            time.sleep(6)
            stable = 0
            previous = None
            for _ in range(22):
                time.sleep(1)
                result = subprocess.run(
                    ["v4l2-ctl", "-d", "/dev/kvmd-video-subdev", "--query-dv-timings"],
                    capture_output=True,
                    text=True,
                    timeout=2,
                )
                match = re.search(
                    r"Active width:\s*(\d+)\s+Active height:\s*(\d+).*?Pixelclock:.*?\(([\d.]+) frames",
                    result.stdout,
                    re.S,
                )
                mode = match.groups() if match else None
                if (
                    mode
                    and (
                        mode[:2] == profile[2:]
                        or (cmd == "qhd" and mode[:2] == ("1920", "1080"))
                    )
                    and 59 <= float(mode[2]) <= 61
                ):
                    stable = stable + 1 if mode == previous else 1
                    if stable >= 3:
                        for name in (hdmi, "kvmd", "kvmd-media"):
                            run("systemctl", "is-active", "--quiet", name)
                        print("Stable HDMI %sx%s at %s Hz" % mode)
                        break
                else:
                    stable = 0
                previous = mode
            else:
                raise RuntimeError("No stable signal for the selected HDMI profile")
        except BaseException:
            restore()
            raise
        stop(guard + ".timer")
        return
    if cmd == "pin":
        pin = blob() if installed is None else local_pin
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
        and installed is None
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
        if installed is None:
            path.write_bytes(blob())
        elif name == "ustreamer":
            continue  # The compatible worker is already part of the image.
        else:
            path.write_bytes((installed / name).read_bytes())
        path.chmod(0o755 if name != "source.py" else 0o644)
    # Code runs as kvmd; source and binary always come from the root-owned directory.
    if cmd == "bench":
        for name in (
            "qhd.nv12",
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
    elif installed is None and not old.exists():
        shutil.copy2(cap, old)
    try:
        if cmd == "live" and installed is None and cap.read_bytes() != (a / "ustreamer").read_bytes():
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
        backend = sys.argv[2] if cmd == "live" and len(sys.argv) > 2 else "python"
        udp = sys.argv[3] if len(sys.argv) > 3 else "segments"
        service(
            unit,
            "-E",
            "RM10_VIDEO=" + backend,
            "-E",
            "RM10_UDP=" + udp,
            str(a / "rm10-moonlight"),
        )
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
    p.add_argument(
        "action",
        choices=[
            "bench",
            "live",
            "pin",
            "stop",
            "status",
            "qhd",
            "mac",
            "wuxga",
            "edid-default",
        ],
    )
    p.add_argument("host")
    p.add_argument("--known-hosts", required=True)
    p.add_argument("--identity", required=True)
    p.add_argument(
        "--crypto",
        choices=("portable", "armv8"),
        help="Video crypto implementation for live or bench (default armv8). Both encrypt video.",
    )
    p.add_argument(
        "--video",
        choices=("direct", "python"),
        help="Live whole-frame C/Rust transport or legacy Python bridge (default direct).",
    )
    p.add_argument(
        "--udp", choices=("gso", "mmsg", "segments"), help="Kernel UDP batching mode"
    )
    args = p.parse_args()
    if args.udp and args.action not in ("live", "bench"):
        p.error("--udp applies only to live or bench")
    if args.video and args.action != "live":
        p.error("--video applies only to live")
    if args.crypto and args.action not in ("bench", "live"):
        p.error("--crypto applies only to bench and live")
    data = []
    if args.action in ("bench", "live"):
        variant = args.crypto or "armv8"
        server = "build/rm10-moonlight" + ("-arm-crypto" if variant == "armv8" else "")
        if not (root / server).is_file():
            p.error(f"Missing {server}. Build both variants with ./build.sh first.")
        print("Moonlight encrypted video backend:", variant, flush=True)
        data = [
            (root / f).read_bytes()
            for f in (
                "source.py",
                "demand.py",
                server,
                "build/native/ustreamer",
            )
        ]
        if args.action == "bench":
            data.extend(
                (root / f).read_bytes()
                for f in (
                    "build/qhd.nv12",
                    "test/pattern.py",
                    "test/ws.py",
                    "../direct-hybrid/tests/native.py",
                    "build/native/pipeline.so",
                    "build/draw.so",
                    "build/private/bench.crt",
                    "build/private/bench.key",
                    "build/private/token",
                )
            )
    if args.action in ("qhd", "mac", "wuxga"):
        data = [(root / "build/lt86102d").read_bytes()]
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
                args.video or "direct",
                args.udp or "segments",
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
