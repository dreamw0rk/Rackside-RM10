#!/usr/bin/python3 -I
"""Installed private-LAN Moonlight controller. No boot or partition writes."""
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


def main(args):
    if os.geteuid() or os.uname().release != "6.12.69-rm10-slice1":
        raise SystemExit("Requires root on RM10 6.12")
    if args == ["prepare"]:
        setup()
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
    if args not in (["start"], ["stop"], ["mode", "normal"], ["mode", "dvbm"]):
        raise SystemExit("moonlight start|stop|status|pin|mode {dvbm|normal}")
    if (RUN / "state/hdmi.lease").exists() and args != ["stop"]:
        raise SystemExit("Disconnect the viewer first")
    if args == ["stop"]:
        ENABLED.unlink(missing_ok=True)
        sp.run(["systemctl", "stop", UNIT], check=True)
        return
    setup()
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
