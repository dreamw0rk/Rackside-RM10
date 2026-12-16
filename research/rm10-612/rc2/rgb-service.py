#!/usr/bin/python3 -I
"""A transient, exclusive RGB session. Systemd runs restore on every exit."""
import contextlib
import fcntl
import hashlib
import os
from pathlib import Path
import re
import socket
import subprocess as sp
import sys
import time

ROOT = Path(__file__).resolve().parent
BASE = Path("/usr/libexec/rm10/hevc")
sys.path[:0] = [str(ROOT), str(BASE)]
import bridge as hw
import session
from bridge import require

STATE = Path("/run/rm10-rgb")
OWNED = STATE / "owned"
PROJECTION = STATE / "profile"
ISP = Path("/run/systemd/system/rm10-isp.service.d/95-rgb.conf")
SKIP = "[Unit]\nConditionPathExists=!/run/rm10-rgb/owned\n"
ORIGINAL = Path("/run/systemd/system/lt86102d.service.d/90-rm10-display.conf")
THERMAL = Path("/sys/class/thermal/thermal_zone0/temp")
CSI = Path("/proc/rkcif-mipi-lvds")
HD = (1920, 1080)
WIDE = (2304, 1440)
NOTES = "3e31fe4a4fa61de5f4e4193c0e56aa9543c33bec817bc3e3b0b2e1fa8550f072"
MODULE = "2e708703c10c95c7876b0b3fe9d0039cff58f727875d88743437fc4c385efbae"


def notify(text):
    addr = os.environ["NOTIFY_SOCKET"]
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sock:
        sock.sendto(text.encode(), ("\0" + addr[1:]) if addr.startswith("@") else addr)


@contextlib.contextmanager
def exclusive(path, mode):
    with path.open(mode) as handle:
        fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def profile():
    active = (hw.RUN / "video").read_bytes()
    require(active == (session.CONFIG / "video").read_bytes(), "video projection differs")
    fields = active.decode().split()
    require(len(fields) == 8 and fields[-1] == "2304x1440"
            and fields[0] == "1" and fields[1] in ("0","10","20","30","40","50","60")
            and (session.CONFIG / "mode").read_text().strip() == "dvbm", "requires 2304x1440 DVBM + Adaptive 422")
    return active, int(fields[1]) * 1000


def csi_errors(text):
    keys = ("csi size err", "err fs/fe not match", "err frm seq", "err crc", "err ecc2", "err ctrl")
    result = []
    for key in keys:
        m = re.search(r"^\s*" + re.escape(key) + r":\s*(\d+)", text, re.M)
        require(m, "no CSI counter " + key)
        result.append(int(m[1]))
    return tuple(result)


def validate_initial():
    require(not hw.MOD.exists() and not hw.DISPLAY.exists() and not ISP.exists()
            and not session.OWNER.exists() and session.READY.is_file(), "unexpected capture state")
    require(hw.ctl("is-active", hw.MOON).strip()=="active", "server offline")
    require(hw.ctl("show","lt86102d","-p","DropInPaths","--value").strip() in ("",str(ORIGINAL)),
            "nonstandard display override")
    require(not ORIGINAL.exists() or ORIGINAL.read_text()==hw.SETTINGS.replace("-H -p","-F -M -p"),
            "persistent override does not match the profile")
    require(Path("/sys/bus/i2c/devices/3-0038/hdmi_out").read_text().strip()=="disconnected",
            "disconnect loop-out first")
    require(hw.status()==WIDE and hw.ready() and session.WIRE.read_text().strip()=="0" and
            "UYVY8_2X8" in hw.fmt() and not Path("/proc/mpp_service/rkvenc0/sessions-info").read_text().strip(),
            "HDMI source busy or wrong mode")
    require(int(THERMAL.read_text())<76500, "temperature")
    return profile()


def reset_bridge():
    require(hw.ready() and not hw.MOD.exists() and hw.RESET.exists()
            and "UYVY8_2X8" in hw.fmt(),"unsafe bridge reset")
    hw.LOADED.touch()
    hw.call("insmod",str(ROOT/"rm10_rgb.ko"),"reset_bridge=1")
    hw.call("rmmod","rm10_rgb")
    hw.LOADED.unlink()


def prepare():
    require(hw.ready() and not hw.MOD.exists(), "busy")
    ISP.parent.mkdir(exist_ok=True)
    with ISP.open("x") as f:
        f.write(SKIP)
    # A normal UI mode change may already have published 90-rm10-display.
    # Layer our temporary 99 override above it, without modifying that file.
    hw.DISPLAY.parent.mkdir(exist_ok=True)
    with hw.DISPLAY.open("x") as f:
        f.write(hw.SETTINGS)
    hw.ctl("daemon-reload")
    hw.ctl("restart","lt86102d")
    hw.quiet(HD,4,22)
    hw.load(False)
    hw.quiet(HD,12,20)
    for attempt in range(2):
        # Qualify a short normal capture first. The LT transmitter can
        # still be in standby until the first STREAMON after a hotplug.
        sp.run([ROOT/"grab","yuv"],user="kvmd",group="kvmd",extra_groups=["video"],
               stdin=sp.DEVNULL,stdout=sp.DEVNULL,timeout=8,check=True)
        d=hw.wait(HD,"after-uyvy")
        require(d["tx"]==hw.NORMAL and d["mode"]==hw.ORIG and d["avi"]=="12280410"
                and d["csc"]==[0,236] and hw.hardware("init")==hw.ORIGINAL and hw.ready(),
                "unqualified HDMI color or bridge")
        hw.RESET.touch()
        try:
            hw.program(restart_tx=True,grouped=True)
            d=hw.wait(HD,"programmed")
            if (d["tx"]==hw.RGB and d["avi"]=="12280410" and d["csc"]==[0,0]
                    and hw.hardware("rgb")==hw.TARGET):
                # A clock rollback can occur after a correct first read.
                hw.quiet(HD,1.5,8)
                if hw.hardware("settled")==hw.TARGET:
                    break
        except RuntimeError as exc:
            if str(exc)!="physical readback mismatch":
                raise
        # A retry is allowed only after a complete independent firmware reset.
        require(attempt==0 and hw.ready(), "lost RGB mode")
        hw.quiet(HD,2,14)
        d=hw.snapshot("after-relock")
        require(d["tx"]==hw.NORMAL and d["mode"]==hw.ORIG and d["avi"]=="12280410"
                and d["csc"]==[0,236] and hw.ready(),"unstable relock")
        require(hw.hardware("reverted")==hw.ORIGINAL, "partial rollback")
        hw.clock_state("reverted-clock")
        hw.DIRTY.unlink()
        # A recovered register image can still lose lock on every
        # clock pulse. Start with a fresh receiver for the next try.
        hw.event("reacquire", attempt=attempt+2)
        reset_bridge()
        hw.ctl("restart","lt86102d")
        hw.quiet(HD,9,23)
    hw.load(True)
    require("RGB888_1X24" in hw.fmt() and "'RGB3'" in hw.call("v4l2-ctl","-d","/dev/video0","--list-formats")
            and hw.hardware("armed")==hw.TARGET and hw.status()==HD, "RGB format unavailable")


def serve(ceiling):
    # 'early' directs the regular paired server's input bridge to HID only.
    session.READY.touch(mode=0o644)
    hw.ctl("start",hw.MOON)
    require(not session.OWNER.exists() and session.READY.exists() and hw.status()==HD
            and hw.ctl("is-active",hw.MOON).strip()=="active", "RGB server failed")
    notify("READY=1\nSTATUS=RGB888 waiting for one authenticated Moonlight session")
    deadline=time.monotonic()+25
    key=None
    while time.monotonic()<deadline:
        key=session.lease()
        if key:
            break
        notify("WATCHDOG=1")
        time.sleep(.08)
    if not key:
        return
    # The input may have been unplugged during the connection window.
    require(hw.status()==HD and hw.hardware("connected")==hw.TARGET
            and session.lease()==key,"changed RGB input or session")
    rate=min(ceiling or 60000,key[1])
    notify("WATCHDOG=1\nSTATUS=RGB888 streaming Adaptive 4:4:4")
    last=None
    with sp.Popen([ROOT/"sender","session444"], user="kvmd", group="kvmd", extra_groups=["video"],
                  cwd=session.STATE, stdin=sp.DEVNULL, stdout=sp.DEVNULL,
                  env={"RM10_RGB_KBPS":str(rate)}) as worker:
        try:
            while worker.poll() is None:
                time.sleep(.6)
                if session.lease()!=key or worker.poll() is not None:
                    break
                notify("WATCHDOG=1")
                require(int(THERMAL.read_text())<81000, "temperature")
                current=csi_errors(CSI.read_text())
                require(last is None or current==last, "new CSI-2 errors")
                last=current
            worker.wait(timeout=3)
            if last is not None:
                print("CSI counters",*last,flush=True)
            require(worker.returncode==0 and session.lease()!=key,"RGB worker stopped")
        finally:
            if worker.poll() is None:
                worker.kill()
                worker.wait(timeout=3)


def start():
    require(not any(STATE.iterdir()),"unfinished RGB recovery")
    # Grace period only for the tail of an earlier authorized disconnect.
    # Never wait out an active viewer or take over a different video route.
    for _ in range(24):
        require(not (session.STATE/"hdmi.lease").exists(),"viewer active")
        if not session.OWNER.exists() and hw.ready():
            break
        time.sleep(.25)
    with exclusive(BASE/"dvbm/picture","rb"):
        data,cap=validate_initial()
        PROJECTION.write_bytes(data)
        OWNED.touch()
        hw.ctl("stop",hw.MOON)
        hw.ACTIVE.touch()
        prepare()
        serve(cap)


def restore(final=False):
    if not OWNED.exists():
        # Start can fail after validating the profile but before taking ownership.
        PROJECTION.unlink(missing_ok=True)
        return
    with exclusive(BASE/"dvbm/picture","rb"):
        # ExecStopPost runs in a different process, after all senders exited.
        hw.ctl("stop",hw.MOON)
        session.READY.unlink(missing_ok=True)
        hw.release_capture()
        for marker in STATE.glob("expired-*"):
            if re.fullmatch(r"expired-[0-9]+",marker.name):
                marker.unlink()
        require(hw.ready(),"video nodes still owned")
        if hw.MOD.exists() and hw.LOADED.exists():
            hw.call("rmmod","rm10_rgb")
        require(not hw.MOD.exists() and "UYVY8_2X8" in hw.fmt(),"module unload")
        hw.LOADED.unlink(missing_ok=True)
        if hw.DIRTY.exists():
            try:
                hw.program(True)
            except Exception as e:
                print("restore via hardware reset",type(e).__name__,flush=True)
            hw.DIRTY.unlink()
        changed=hw.DISPLAY.exists() or hw.RESET.exists()
        for path,body in ((hw.DISPLAY,hw.SETTINGS),(ISP,SKIP)):
            if path.exists():
                require(path.read_text()==body,"unexpected override")
                path.unlink()
        hw.ctl("daemon-reload")
        if changed:
            hw.RESET.touch()
            reset_bridge()
            hw.ctl("restart","lt86102d")
            try:
                d=hw.wait(WIDE,"restored",12)
                require(d["tx"]==hw.NORMAL and d["mode"]==hw.ORIG,"unconfirmed bridge restore")
                hw.quiet(WIDE,3,12)
                hw.call("v4l2-ctl","-d","/dev/video0","--set-fmt-video=width=2304,height=1440,pixelformat=UYVY")
            except RuntimeError as exc:
                if not final or str(exc)!="no stable HDMI timing":
                    raise
                # EDID is back, the companion was removed and reset was
                # successful. Allow the stock fallback on an absent input.
                print("No stable HDMI input, restoring normal server",flush=True)
            hw.RESET.unlink(missing_ok=True)
        require(PROJECTION.read_bytes()==profile()[0],"profile changed")
        hw.ACTIVE.unlink(missing_ok=True)
    # Release picture before systemd starts the ISP proof. Retain the
    # recovery marker until the paired service has actually started.
    hw.ctl("start",hw.MOON)
    require(hw.ctl("is-active",hw.MOON).strip()=="active","server restart failed")
    if not final:
        require(session.READY.exists(),"DVBM not ready")
    OWNED.unlink()
    PROJECTION.unlink()
    print("DVBM restored" if session.READY.exists() else "Normal fallback active",flush=True)


def main(cmd):
    require(cmd in ("start","restore") and os.geteuid()==0 and os.uname().release=="6.12.69-rm10-slice1","unsupported")
    require(hashlib.sha256(Path("/sys/kernel/notes").read_bytes()).hexdigest()==NOTES and
            hashlib.sha256((ROOT/"rm10_rgb.ko").read_bytes()).hexdigest()==MODULE,"unsupported kernel or module")
    hw.TOOL=hw.lt.identify()[0]
    hw.TARGET=(0x22,*hw.TARGET[1:])
    STATE.mkdir(mode=0o700,exist_ok=True)
    require(STATE.lstat().st_uid==0 and STATE.lstat().st_mode & 0o7777==0o700 and not STATE.is_symlink(),"unsafe state")
    os.chdir(STATE)
    with exclusive(hw.RUN.parent/"rm10-hevc-control.lock","a"):
        if cmd=="start":
            start()
        else:
            try:
                restore()
            except (OSError, RuntimeError, sp.SubprocessError):
                if not OWNED.exists():
                    raise
                # A delayed source or an occupied video node may clear.
                # Replay only our own pending recovery, never start RGB.
                time.sleep(2)
                restore(final=True)


if __name__=="__main__":
    main(sys.argv[1])
