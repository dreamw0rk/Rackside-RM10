#!/usr/bin/python3 -I
"""Installed private-LAN Moonlight controller. No boot or partition writes."""
import fcntl
import json
import getpass
import ipaddress
import os
from pathlib import Path
import pwd
import stat
import subprocess as sp
import sys
import tempfile

CONFIG = Path("/userdata/system/rm10-hevc")
RUN = Path("/run/rm10-moonlight")
UNIT = "rm10-moonlight"
MODE = CONFIG / "mode"
ENABLED = CONFIG / "enabled"
LAN = tuple(map(ipaddress.ip_network, ["10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16"]))


def addresses(value):
    peer, _, address, _ = value.split()
    pair = tuple(map(ipaddress.IPv4Address, (peer, address)))
    if pair[0] == pair[1] or not all(any(ip in net for net in LAN) for ip in pair):
        raise ValueError("Use a direct IPv4 LAN SSH connection from the Moonlight client")
    return pair


def write(path, text):
    with tempfile.NamedTemporaryFile(mode="w", dir=path.parent, delete=False) as f:
        f.write(text)
        f.flush()
        os.fsync(f.fileno())
    os.replace(f.name, path)


def directory(path, uid, gid, mode):
    path.mkdir(exist_ok=True)
    st = path.lstat()
    if not stat.S_ISDIR(st.st_mode) or st.st_uid not in (0, uid):
        raise RuntimeError("Unexpected directory owner or type")
    os.chown(path, uid, gid)
    path.chmod(mode)


def setup():
    user = pwd.getpwnam("kvmd")
    uid, gid = user.pw_uid, user.pw_gid
    directory(CONFIG, 0, gid, 0o710)
    directory(CONFIG / "home", uid, gid, 0o700)
    directory(RUN, 0, 0, 0o755)
    directory(RUN / "state", uid, gid, 0o710)
    directory(RUN / "mouse", 0, gid, 0o750)


def refuse(message):
    print(message, file=sys.stderr)
    raise SystemExit(2)


def locked():
    # Both the SSH CLI and the restricted web actions serialize mutations.
    lock = (RUN.parent / "rm10-hevc-control.lock").open("a")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BaseException:
        lock.close()
        raise
    return lock


def configured():
    try:
        bind, peer = (CONFIG / "address").read_text().splitlines()
        if not bind.startswith("RM10_BIND=") or not peer.startswith("RM10_PEER="):
            return False
        addresses(f"{peer[10:]} 0 {bind[10:]} 0")
        return True
    except (OSError, ValueError):
        return False


def status():
    active = sp.check_output(["systemctl", "show", "-p", "ActiveState", "--value", UNIT],
                             timeout=3, text=True).strip()
    running = active == "active"
    session = (RUN / "state/hdmi.lease").exists()
    requested = "dvbm" if MODE.is_file() and MODE.read_text().strip() == "dvbm" else "normal"
    ready = (RUN / "early").is_file() and requested == "dvbm"
    try:
        reason = (RUN / "issue").read_text().strip()
    except FileNotFoundError:
        reason = ""
    if requested != "dvbm" or ready or not ENABLED.exists():
        reason = ""
    if reason not in {"checking", "busy", "proof", "stream", "late", "timing"}:
        reason = ""
    try:
        hdmi = Path("/sys/bus/i2c/devices/1-002b/colorimetry").read_text().strip()
    except OSError:
        hdmi = "unknown"
    if hdmi not in {"bt709", "bt601", "bt2020", "srgb"}:
        hdmi = "unknown"
    return dict(hdmi=hdmi, configured=configured(), enabled=ENABLED.exists(), running=running,
                busy=active in {"activating", "deactivating", "reloading"} or reason == "checking",
                session=session, requested=requested,
                ready=("dvbm" if ready else "normal") if running else "off", reason=reason)


def apply_web(action):
    info = status()
    if info["busy"] or info["session"]:
        refuse("Wait for the check to finish and disconnect Moonlight before changing settings.")
    if action == "disable":
        change(["stop"])
        return
    if not info["configured"]:
        refuse("Set up the Moonlight client over SSH first.")
    if action == "enable":
        if info["running"]:
            refuse("Moonlight is already running.")
        mode = info["requested"]
    elif action == "retry":
        if not (info["running"] and info["requested"] == "dvbm" and info["ready"] == "normal"):
            refuse("A new DVBM check is not needed.")
        mode = "dvbm"
    elif action in ("normal", "dvbm"):
        mode = action
    else:
        refuse("Unknown Moonlight command")
    if mode == "dvbm" and (info["enabled"] or action == "enable"):
        if sp.run(["fuser", "/dev/video0"], capture_output=True, timeout=2).returncode != 1:
            refuse("Close web KVM and wait 15 seconds for HDMI capture to stop.")
    if (RUN / "state/hdmi.lease").exists():
        refuse("Disconnect Moonlight first.")
    # Never change the SSH-established LAN binding through the web API.
    change(["enable"] if action == "enable" else ["mode", mode])


def main(args):
    if os.geteuid() or os.uname().release != "6.12.69-rm10-slice1":
        raise SystemExit("Requires root on RM10 6.12")
    if args == ["prepare"]:
        setup()
        return
    if args[:1] == ["web"]:
        if len(args) != 2 or args[1] not in ("status", "enable", "disable", "normal", "dvbm", "retry"):
            refuse("Unknown Moonlight command")
        if args[1] == "status":
            print(json.dumps(status()))
            return
        try:
            with locked():
                apply_web(args[1])
            print(json.dumps(status()))
        except BlockingIOError:
            refuse("Another change is in progress")
        except (OSError, sp.SubprocessError):
            refuse("Could not apply the change. Refresh to check the service.")
        return
    peer, ip = addresses(os.environ.get("SSH_CONNECTION", ""))
    if args == ["status"]:
        print("autostart", ENABLED.exists(), "requested", MODE.read_text().strip() if MODE.exists() else "normal",
              "ready", "dvbm" if (RUN / "early").is_file() else "normal",
              "session", (RUN / "state/hdmi.lease").exists())
        sp.run(["systemctl", "is-active", UNIT, "rm10-ml-demand", "rm10-isp"])
        return
    if args == ["pin"]:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from deploy import remote
        pin = getpass.getpass("Moonlight PIN: ").strip().encode()
        if len(pin) != 4 or not pin.isdigit():
            raise SystemExit("Expected four digits")
        sys.argv = [sys.argv[0], "pin"]
        remote(installed=Path(__file__).parent, local_pin=pin)
        return
    if args == ["enable"]:
        raise SystemExit(2)
    with locked():
        change(args, peer, ip)


def change(args, peer=None, ip=None):
    if args not in (["start"], ["enable"], ["stop"], ["mode", "normal"], ["mode", "dvbm"]):
        raise SystemExit("moonlight start|stop|status|pin|mode {dvbm|normal}")
    if (RUN / "state/hdmi.lease").exists() and args != ["stop"]:
        raise SystemExit("Disconnect the viewer first")
    if args == ["stop"]:
        ENABLED.unlink(missing_ok=True)
        sp.run(["systemctl", "stop", UNIT], check=True)
        return
    setup()
    if args in (["start"], ["enable"]):
        if args == ["start"]:
            write(CONFIG / "address", f"RM10_BIND={ip}\nRM10_PEER={peer}\n")
        if not MODE.exists():
            write(MODE, "normal\n")
        ENABLED.touch(mode=0o600)
    else:
        write(MODE, args[1] + "\n")
    if ENABLED.exists():
        sp.run(["systemctl", "restart", UNIT], check=True)


if __name__ == "__main__":
    main(sys.argv[1:])
