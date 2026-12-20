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
import re
import time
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


def write(path, text, mode=0o600):
    f = tempfile.NamedTemporaryFile(mode="w", dir=path.parent, delete=False)
    try:
        with f:
            f.write(text)
            f.flush()
            os.fchmod(f.fileno(), mode)
            os.fsync(f.fileno())
        os.replace(f.name, path)
    finally:
        Path(f.name).unlink(missing_ok=True)
    if path.parent == CONFIG:
        fd = os.open(CONFIG, os.O_RDONLY | os.O_DIRECTORY)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)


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
    # The local HID proxy is in KVMD's Unix peer allowlist. Only the proxy
    # creates the bridge socket. The Moonlight group may traverse to it.
    directory(RUN / "mouse", pwd.getpwnam("kvmd-localhid").pw_uid, gid, 0o710)


def bind_interface():
    try:
        lines = (CONFIG / "address").read_text().splitlines()
        bind = next((line[10:].strip() for line in lines if line.startswith("RM10_BIND=")), "")
        if bind:
            ipaddress.IPv4Address(bind)
            out = sp.check_output(
                ["ip", "-o", "-4", "addr", "show", "to", bind],
                text=True, timeout=2, stderr=sp.DEVNULL,
            )
            for row in out.splitlines():
                parts = row.split()
                if len(parts) >= 2 and re.fullmatch(r"[A-Za-z0-9_.:-]{1,15}", parts[1]):
                    return parts[1]
    except (OSError, ValueError, sp.SubprocessError):
        pass
    try:
        best = None
        for line in Path("/proc/net/route").read_text().splitlines()[1:]:
            parts = line.split()
            if len(parts) >= 7 and parts[1] == "00000000" and (int(parts[3], 16) & 1):
                metric = int(parts[6])
                if best is None or metric < best[0]:
                    best = (metric, parts[0])
        if best and re.fullmatch(r"[A-Za-z0-9_.:-]{1,15}", best[1]):
            return best[1]
    except (OSError, ValueError):
        pass
    return None


def setup_pacing(iface=None):
    iface = iface or bind_interface()
    if not iface or not re.fullmatch(r"[A-Za-z0-9_.:-]{1,15}", iface):
        return False
    try:
        res = sp.run(
            ["tc", "qdisc", "replace", "dev", iface, "root", "fq"],
            timeout=2, stdout=sp.DEVNULL, stderr=sp.DEVNULL,
        )
        return res.returncode == 0
    except (OSError, sp.SubprocessError):
        return False


def setup_rt_affinity(
    interrupts=Path("/proc/interrupts"),
    irq_root=Path("/proc/irq"),
    cpufreq_root=Path("/sys/devices/system/cpu/cpufreq"),
    cpu_count=None,
    net_iface=None,
):
    """Best-effort CPU/IRQ pinning and schedutil selection on 4-core RM10."""
    cpus = os.cpu_count() if cpu_count is None else cpu_count
    if (cpus or 1) < 4:
        return
    media_irqs = {"rkcifhw", "rkisp_hw", "21f40000.rkvenc"}
    net_irqs = {"eth0"}
    iface = bind_interface() if net_iface is None else net_iface
    if iface:
        net_irqs.add(iface)
    try:
        lines = Path(interrupts).read_text().splitlines()
    except OSError:
        lines = []
    for line in lines:
        m = re.match(r"^\s*(\d+):\s*(.*)$", line)
        if not m:
            continue
        num, rest = m.group(1), m.group(2)
        tokens = set(re.split(r"[\s,]+", rest))
        target = "1" if tokens & media_irqs else "2" if tokens & net_irqs else None
        if target is None:
            continue
        try:
            (Path(irq_root) / num / "smp_affinity_list").write_text(target + "\n")
        except OSError:
            pass
    try:
        policies = sorted(Path(cpufreq_root).glob("policy*"))
    except OSError:
        policies = []
    for policy in policies:
        try:
            avail = (policy / "scaling_available_governors").read_text().split()
            if "schedutil" in avail:
                (policy / "scaling_governor").write_text("schedutil\n")
        except OSError:
            pass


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


# Only these flags may reach the HDMI daemon, including during early startup.
TIMINGS = {"2304x1440": "-F -M", "1920x1200": "-W", "2560x1440": "-Q", "1920x1080": "-H",
           "3440x1440": "-U"}


def dvbm_modes():
    modes = ["2304x1440"]
    feature = Path("/sys/module/video_rkisp/parameters/rm10_modes")
    try:
        if feature.read_text().strip() == "1":
            root = Path(__file__).resolve().parent / "dvbm"
            for size in TIMINGS:
                if size != "3440x1440" and size not in modes and all(os.access(root/size/b, os.X_OK)
                                             for b in ("isp-source", "picture", "synth")):
                    modes.append(size)
    except OSError:
        pass
    return modes

OVERRIDE = Path("/run/systemd/system/lt86102d.service.d/90-rm10-display.conf")
DEFAULT = "video.2304x1440.0.0.9.20.150.5000.0"
FIELDS = ("adaptive", "cap", "boost", "aux", "idle", "repeat", "wait")


def parse_video(action):
    try:
        return validate_video(action)
    except ValueError as error:
        refuse(str(error))


def validate_video(action):
    parts = action.split(".")
    if (len(parts)!=9 or parts[0]!="video" or parts[1] not in TIMINGS or
            not all(p.isascii() and p.isdecimal() and 1<=len(p)<=5 for p in parts[2:])):
        raise ValueError("Invalid video settings.")
    nums = list(map(int,parts[2:]))
    adaptive, cap, boost, aux, idle, repeat, wait = nums
    if ((adaptive and parts[1]=="3440x1440") or adaptive not in (0,1) or cap not in (0,10,20,30,40,50,60) or
            boost not in (0,3,6,9,12) or aux not in (5,10,15,20,25,30) or
            not 150<=idle<=2000 or not 500<=repeat<=10000 or not 0<=wait<=3500):
        raise ValueError("Unsupported video settings.")
    return dict(zip(FIELDS,nums),resolution=parts[1])


def video_line(q):
    return " ".join(str(q[k]) for k in (*FIELDS, "resolution")) + "\n"


def read_video(path):
    st = path.lstat()
    if not stat.S_ISREG(st.st_mode) or not 0 < st.st_size <= 96:
        raise ValueError("Invalid video profile")
    line = path.read_text(encoding="ascii")
    fields = line.split()
    if len(fields) != 8:
        raise ValueError("Incomplete video profile")
    q = validate_video("video." + fields[-1] + "." + ".".join(fields[:-1]))
    if line != video_line(q):
        raise ValueError("Noncanonical video profile")
    return q


def saved_video():
    try:
        return read_video(CONFIG / "video"), False
    except FileNotFoundError:
        return parse_video(DEFAULT), False
    except (OSError, ValueError):
        # Keep HDMI and the recovery UI usable. Never rewrite a damaged profile on boot.
        return parse_video(DEFAULT), True


def video_settings():
    return saved_video()[0]


def restore_video():
    q, invalid = saved_video()
    if invalid:
        print("Unreadable Moonlight video profile, using defaults", file=sys.stderr)
    write(RUN / "video", video_line(q), 0o644)


def timing():
    try:
        data=sp.check_output(["v4l2-ctl","-d","/dev/kvmd-video-subdev","--query-dv-timings"],
                             text=True,timeout=2,stderr=sp.DEVNULL)
        dims=[re.search(r"Active "+axis+r":\s+([0-9]{2,4})\b",data) for axis in ("width","height")]
        size = "x".join(item.group(1) for item in dims) if all(dims) else ""
        if size and "progressive" not in data:
            return ""
        if size == "3440x1440":
            if not re.search(r"\((?:39\.9\d|40\.0[01]) frames per second\)", data):
                return ""
        elif size and not re.search(r"\((?:59\.9\d|60\.0[01]) frames per second\)", data):
            return ""
        return size
    except (OSError, sp.SubprocessError):
        return ""


def store_video(q):
    # All writers hold the controller lock with the viewer disconnected.
    # Publish a complete projection for the non-root encoder before committing.
    line = video_line(q)
    previous, invalid = saved_video()
    write(RUN / "video", line, 0o644)
    try:
        if invalid or q != previous or not (CONFIG / "video").exists():
            write(CONFIG / "video", line)
    except OSError:
        # A directory sync can fail after rename. Restore the previous EDID
        # preference as well as the runtime projection in that case.
        try:
            if previous != q and saved_video() == (q, False):
                write(CONFIG / "video", video_line(previous))
        finally:
            restore_video()
        raise


def display_args(resolution):
    return ["/usr/sbin/lt86102d", *TIMINGS[resolution].split(),
            "-p", "/userdata/system/kvmd/privacy", "-w", "/run/kvmd/ustreamer.sock"]


def display_override(resolution):
    return "[Service]\nExecStart=\nExecStart=" + " ".join(display_args(resolution)) + "\n"


def apply_video(action,info):
    target = parse_video(action)
    old = video_settings()
    if target["adaptive"] and target["resolution"] not in dvbm_modes():
        refuse("This kernel or encoder does not support that HDMI profile.")
    if target["adaptive"] and info["requested"]!="dvbm":
        refuse("Select DVBM before enabling adaptive color.")
    if not RUN.is_dir() or not CONFIG.is_dir():
        setup()
    if target["resolution"]==old["resolution"]:
        store_video(target)
        return
    if sp.run(["fuser","/dev/video0","/dev/video11","/dev/video12"],
              capture_output=True,timeout=2).returncode!=1:
        refuse("Close web KVM and wait for HDMI capture to stop.")
    if (RUN/"state/hdmi.lease").exists():
        refuse("Disconnect Moonlight first.")
    previous = OVERRIDE.read_text() if OVERRIDE.exists() else None
    if previous is not None and previous!=display_override(old["resolution"]):
        refuse("Display override changed outside this page.")
    # Check the requested timing after hotplug, reverting a rejected EDID.
    def command(*args):
        sp.run(["systemctl",*args],check=True,timeout=43,stdout=sp.DEVNULL)
    def restart():
        command("daemon-reload")
        command("restart","lt86102d")
    OVERRIDE.parent.mkdir(exist_ok=True,parents=True)
    if info["running"]:
        command("stop",UNIT)
    try:
        write(OVERRIDE,display_override(target["resolution"]))
        restart()
        for _ in range(15):
            time.sleep(1)
            if timing()==target["resolution"]:
                store_video(target)
                break
        else:
            raise OSError("HDMI timing mismatch")
    except (OSError,sp.SubprocessError):
        if previous is None:
            OVERRIDE.unlink(missing_ok=True)
        else:
            write(OVERRIDE,previous)
        restart()
        time.sleep(6)
        refuse("Could not verify the requested HDMI timing. Restored the previous preference.")
    finally:
        if info["running"]:
            command("start",UNIT)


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
    if reason not in {"checking", "busy", "proof", "stream", "late", "timing", "fullframe"}:
        reason = ""
    try:
        hdmi = Path("/sys/bus/i2c/devices/1-002b/colorimetry").read_text().strip()
    except OSError:
        hdmi = "unknown"
    if hdmi not in {"bt709", "bt601", "bt2020", "srgb"}:
        hdmi = "unknown"
    video, invalid = saved_video()
    rgb = (RUN.parent / "rm10-rgb/owned").is_file()
    return dict(hdmiModes=list(TIMINGS), dvbmModes=dvbm_modes(), video=video, videoFallback=invalid, signal=timing(), hdmi=hdmi, configured=configured(), enabled=ENABLED.exists(), running=running,
                busy=active in {"activating", "deactivating", "reloading"} or reason == "checking",
                session=session, requested=requested,
                ready=("rgb444" if rgb else "dvbm" if ready else "normal") if running else "off", reason=reason)


def apply_web(action):
    info = status()
    if info["busy"] or info["session"]:
        refuse("Wait for the check to finish and disconnect Moonlight before changing settings.")
    if action.startswith("video."):
        apply_video(action,info)
        return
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
        if sp.run(["fuser", "/dev/video0", "/dev/video11", "/dev/video12"],
                  capture_output=True, timeout=2).returncode != 1:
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
        restore_video()
        setup_pacing()
        setup_rt_affinity()
        return
    if args == ["display"]:
        # Also runs when the Moonlight server is disabled. Do not hotplug twice.
        argv = display_args(video_settings()["resolution"])
        os.execv(argv[0], argv)
        return
    if args[:1] == ["web"]:
        if len(args) != 2 or (args[1] not in ("status", "enable", "disable", "normal", "dvbm", "retry")
                              and not args[1].startswith("video.")):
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
              "ready", status()["ready"],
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
        write(ENABLED, "")
    else:
        write(MODE, args[1] + "\n")
    if ENABLED.exists():
        sp.run(["systemctl", "restart", UNIT], check=True)


if __name__ == "__main__":
    main(sys.argv[1:])
