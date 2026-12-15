"""Local migration of an existing volatile 6.1 server to an opt-in RC2 home.

Run on the board over the same SSH connection as the working server.
No identity bytes or peer addresses leave the board. Never replaces an
existing persistent home. Does not install, select a slot or reboot.
"""
import ipaddress
import os
from pathlib import Path
import pwd
import shutil
import stat
import subprocess as sp
import sys
import tempfile
import tomllib

SOURCE = Path("/run/rm10-moonlight/state")
DEST = Path("/userdata/system/rm10-hevc")
FILES = (".config/mooncrater/cert.pem", ".config/mooncrater/key.pem",
         ".local/share/mooncrater/state.toml")


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def checked_address():
    peer, _, ip, _ = os.environ["SSH_CONNECTION"].split()
    nets = [ipaddress.ip_network(s) for s in ["10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16"]]
    require(peer != ip and all(any(ipaddress.IPv4Address(a) in n for n in nets)
                               for a in (peer, ip)), "Private LAN required")
    active = sp.check_output(["systemctl", "show", "rm10-moonlight",
                              "-p", "Environment", "--value"], text=True).split()
    lines = ["RM10_BIND=" + ip, "RM10_PEER=" + peer]
    require(all(line in active for line in lines), "SSH and active endpoints do not match")
    return "\n".join(lines) + "\n"


def read_private(base, name, uid):
    fd = os.open(base, os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        parts = name.split("/")
        for part in parts[:-1]:
            child = os.open(part, os.O_DIRECTORY | os.O_NOFOLLOW, dir_fd=fd)
            os.close(fd)
            fd = child
        with os.fdopen(os.open(parts[-1], os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK,
                               dir_fd=fd), "rb") as f:
            s = os.fstat(f.fileno())
            require(stat.S_ISREG(s.st_mode) and s.st_uid == uid and s.st_nlink == 1
                    and 0 < s.st_size <= 131072, "Unexpected identity file")
            data = f.read(131073)
            require(len(data) == s.st_size, "Changing identity")
            return data
    finally:
        os.close(fd)


def migrate(address, user):
    require(not os.path.lexists(DEST), "Existing configuration, refusing to replace it")
    require(not (SOURCE / "hdmi.lease").exists(), "Viewer active")
    tmp = Path(tempfile.mkdtemp(prefix=".hevc-", dir=DEST.parent))
    try:
        home = tmp / "home"
        for name in FILES:
            data = read_private(SOURCE, name, user.pw_uid)
            if name.endswith(".toml"):
                state = tomllib.loads(data.decode())
                require(state.get("unique_id") and state.get("clients") and state.get("paired_certs"),
                        "Missing pairing state")
            path = home / name
            path.parent.mkdir(parents=True, exist_ok=True)
            with path.open("xb") as output:
                output.write(data)
            path.chmod(0o600)
        for path in [home, *home.rglob("*")]:
            os.chown(path, user.pw_uid, user.pw_gid)
            if path.is_dir():
                path.chmod(0o700)
        for name in FILES:
            require(read_private(SOURCE, name, user.pw_uid) == read_private(home, name, user.pw_uid),
                    "Pairing state changed")
        (tmp / "address").write_text(address)
        (tmp / "mode").write_text("dvbm\n")
        (tmp / "enabled").touch(mode=0o600)
        os.chown(tmp, 0, user.pw_gid)
        tmp.chmod(0o710)
        require(not os.path.lexists(DEST) and not (SOURCE / "hdmi.lease").exists(), "State changed")
        tmp.rename(DEST)
        os.sync()
    finally:
        if tmp.exists():
            shutil.rmtree(tmp)


if __name__ == "__main__":
    require(sys.argv[1:] == ["save"] and os.geteuid() == 0 and os.uname().release == "6.1.172",
            "Expected explicit save on 6.1.172")
    require(Path("/userdata/system/os/state").read_text().strip() == "active=a",
            "Expected confirmed slot A")
    os.umask(0o077)
    migrate(checked_address(), pwd.getpwnam("kvmd"))
    print("Local Moonlight identity copied and verified")
