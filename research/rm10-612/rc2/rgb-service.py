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
LOOP_OUT = Path("/sys/bus/i2c/devices/3-0038/hdmi_out")
CSI = Path("/proc/rkcif-mipi-lvds")
HD = (1920, 1080)
WIDE = (2304, 1440)
FULL = os.getenv("RM10_RGB_WIDE", "0") == "1"
SIZE = WIDE if FULL else HD
SUFFIX = "-wide" if FULL else ""
AVI = "12080800" if FULL else "12280410"
OWNER_MODE = b"wide" if FULL else b"hd"
NOTES = "3e31fe4a4fa61de5f4e4193c0e56aa9543c33bec817bc3e3b0b2e1fa8550f072"
MODULE = "5306674e045cb5c794fbfd629d7dfe9eed0811b69e9033cf26a2c3f8bd67e068"


def notify(text):
    addr = os.environ["NOTIFY_SOCKET"]
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sock:
        sock.sendto(text.encode(), ("\0" + addr[1:]) if addr.startswith("@") else addr)


@contextlib.contextmanager
def exclusive(path, mode):
    with path.open(mode) as handle:
        fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


@contextlib.contextmanager
def wait_exclusive(path, mode, timeout=10.0):
    with path.open(mode) as handle:
        deadline = time.monotonic() + timeout
        while True:
            try:
                fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except BlockingIOError:
                if time.monotonic() >= deadline:
                    raise
                time.sleep(0.05)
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
    require(LOOP_OUT.read_text().strip()=="disconnected",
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


def bridge_irq():
    # The supported board has a dedicated line. Detect a complete loss and
    # re-lock even if two V4L2 timing queries report identical dimensions.
    rows = [s.split() for s in Path("/proc/interrupts").read_text().splitlines()
            if s.rstrip().lower().endswith(" lt6911c")]
    require(len(rows) == 1, "missing or ambiguous LT6911C IRQ")
    counters = []
    for word in rows[0][1:]:
        if not word.isdecimal():
            break
        counters.append(int(word))
    require(counters, "missing LT6911C IRQ counters")
    return sum(counters)


def wide_read(tool, fields):
    # Hold the MCU for at most four fields per I2C_RDWR. Each transfer
    # closes 80EE before yielding. The caller fences the entire observation
    # with the dedicated IRQ count, including the gaps between transfers.
    blocks = []
    for start in range(0, len(fields), 4):
        if start:
            time.sleep(0.060)
        blocks.extend(hw.lt.transfer(tool, fields[start:start + 4]))
    return blocks


def qualify_source(d):
    require(d["tx"] == hw.NORMAL and d["mode"] == hw.ORIG and d["avi"] == AVI
            and d["csc"] == [0, hw.ORIGINAL[1]]
            and hw.hardware("init", reader=wide_read if FULL else None) == hw.ORIGINAL
            and hw.ready(), "unqualified HDMI color or bridge")


def commit_wide(rearm):
    # The bus runs at 100 kHz. Opening 80EE holds the MCU. Use the bank
    # already selected after each group of writes to verify all six fields.
    # Clock controls and calibration are read during qualification only.
    require(hw.REGS == (0xB041,0xA055,0xA057,0xC217,0xC212,0xA050)
            and hw.TARGET == (0x33,0,0,0x26,0x24,4), "unknown wide profile")
    ops = hw.lt.gate(True)
    bank = None
    for reg, val in zip(hw.REGS, hw.TARGET):
        if reg >> 8 != bank:
            bank = reg >> 8
            ops += hw.lt.write_pair(0xff, bank)
        ops += hw.lt.write_pair(reg & 255, val)
        if reg == 0xC217:
            continue  # Both C2 registers are checked after writing C212.
        ops += ["w1@0x2b", hex(reg & 255), "r6" if reg == 0xC212 else "r1"]
    ops += hw.lt.gate(False)
    require(sum(x.startswith(("w","r")) for x in ops) == 24, "unexpected wide transfer")
    if rearm:
        require(hw.DIRTY.is_file(), "missing recovery marker")
    else:
        hw.DIRTY.touch(exist_ok=False)
    try:
        reply = hw.call(hw.TOOL, "-f", "-y", "1", *ops, timeout=3)
    except BaseException:
        hw.call(hw.TOOL, "-f", "-y", "1", *hw.lt.gate(False), timeout=3)
        raise
    data = bytes(int(v, 16) for v in reply.split())
    require(len(data) == 10, "incomplete wide readback")
    # B041, A055, A057, C212..C217, A050.
    got = (data[0], data[1], data[2], data[8], data[3], data[9])
    hw.event("in-transaction", profile=bytes(got).hex())
    require(got == hw.TARGET, "wide readback mismatch")


def qualify_wide(deadline):
    # Sampling registers can disturb an in-progress re-lock. V4L2 uses
    # cached timings here. Wait passively before opening the register gate.
    deadline = min(deadline, time.monotonic() + 34)
    # Do not phase-lock repeated observations to the firmware's recovery.
    for n, settle in enumerate((0.55, 2.1, 2.7, 3.25, 3.8)):
        if time.monotonic() >= deadline:
            break
        # Repeated IRQs can consume the old nine-second passive timeout
        # even though the last lock is sound. Share the remaining time
        # with the next observation. This never extends the write deadline.
        budget = min(16 if n else 9, deadline-time.monotonic())
        if budget <= settle:
            break
        hw.quiet(SIZE, settle, budget, precise=True)
        epoch = bridge_irq()
        d = hw.snapshot("after-uyvy", reader=wide_read)
        # The interrupt can trail an apparently valid observation by ~275 ms.
        time.sleep(0.32)
        if bridge_irq() == epoch and hw.verified(d, SIZE):
            # The two firmware mode bytes may settle after the physical
            # path (observed 01 ff, 00 01 and 01 00). Keep the registers
            # untouched until both bytes are exactly UYVY. Refuse a new
            # input or any non-stock TX or CSC immediately.
            if (d["mode"] != hw.ORIG and d["tx"] == hw.NORMAL
                    and d["avi"] == AVI and d["csc"] == [0, hw.ORIGINAL[1]]):
                hw.event("mode-not-ready", check=n+1)
                continue
            qualify_source(d)
            time.sleep(0.10)
            try:
                cfg = hw.clock_state("clock-before")
            except RuntimeError as exc:
                if str(exc) != "unexpected clock state":
                    raise
                # 0x900f can still be in its firmware pulse (7f -> ff).
                # Leave the gate closed and requalify. Never force the bit.
                hw.event("clock-not-ready", check=n+1)
                continue
            # A lost IRQ invalidates all observations. Return to a full
            # qualification instead of waiting for the old epoch to settle.
            stable = hw.quiet(SIZE, 1.5, 6, precise=True, unchanged=lambda: bridge_irq()==epoch)
            if stable is not False and hw.status() == SIZE and hw.ready() and bridge_irq() == epoch:
                return epoch, cfg
        hw.event("source-changed", check=n+1)
    raise RuntimeError("no stable source before RGB")


def settle_wide(epoch):
    # Only an observed IRQ can classify a loss of timing as a relock.
    # A mismatched read, short transfer or I/O error always fails closed.
    def quiet(seconds):
        try:
            hw.quiet(SIZE, seconds, 7, precise=True)
        except RuntimeError as exc:
            if str(exc) != "no stable HDMI timing" or bridge_irq() == epoch:
                raise
            return False
        return bridge_irq() == epoch

    if not quiet(1.5):
        return False
    divider, lock, avi = hw.lt.transfer(hw.TOOL, ((0xB041,1), (0xD211,1), (0xC071,4)))
    hw.event("settled", divider=divider.hex(), lock=lock[0], avi=avi.hex())
    require(avi.hex() == AVI, "wide AVI changed")
    require(lock == b"\x55" and divider == b"\x33", "wide divider changed")
    return quiet(1.1)


def check_rearm():
    # We still hold both locks and have never started a viewer or loaded
    # the RGB module. A changed route, owner or profile cancels recovery.
    require(OWNED.read_bytes() == b"wide" and hw.ACTIVE.exists() and hw.RESET.exists()
            and hw.DIRTY.is_file() and PROJECTION.read_bytes() == profile()[0]
            and not session.OWNER.exists() and session.WIRE.read_text().strip() == "0"
            and LOOP_OUT.read_text().strip() == "disconnected" and not hw.MOD.exists()
            and hw.ready(), "wide recovery ownership changed")


def prepare_wide():
    require(FULL and SIZE == WIDE and hw.RESET.exists() and hw.ACTIVE.exists()
            and not hw.MOD.exists() and not hw.DIRTY.exists() and hw.ready(), "wide not armed")
    deadline = time.monotonic() + 43
    epoch, cfg = qualify_wide(deadline)
    for attempt in (1, 2):
        if attempt == 2:
            # The IRQ handler drops the mode on the first edge. It can
            # publish the mode again by polling after FW_CHECK_MS (1500 ms),
            # without a second edge. Require *both* an IRQ and a fresh,
            # stable, fully qualified UYVY bridge. Never replay on IRQ alone.
            check_rearm()
            hw.quiet(SIZE, 3.8, 10)
            new_epoch = bridge_irq()
            require(new_epoch > epoch, "no new HDMI interrupt")
            current, new_cfg = qualify_wide(deadline)
            # Losses during read-only qualification restart its quiet
            # window. Only use an uninterrupted observation of the source.
            require(current >= new_epoch and new_cfg == cfg, "source changed during recovery")
            check_rearm()
            epoch = current
            hw.event("rearmed", irq=epoch)
        require(not hw.MOD.exists() and hw.ready() and hw.status() == SIZE
                and bridge_irq() == epoch and time.monotonic() < deadline, "wide no longer idle")
        commit_wide(attempt == 2)
        hw.event("committed", irq=epoch, attempt=attempt)
        if settle_wide(epoch):
            return epoch
        hw.event("post-commit-relock", irq=bridge_irq(), attempt=attempt)
    raise RuntimeError("repeated HDMI re-lock before RGB")


def prepare():
    require(hw.ready() and not hw.MOD.exists(), "busy")
    ISP.parent.mkdir(exist_ok=True)
    with ISP.open("x") as f:
        f.write(SKIP)
    # A normal UI mode change may already have published 90-rm10-display.
    # Layer our temporary 99 override above it, without modifying that file.
    if not FULL:
        hw.DISPLAY.parent.mkdir(exist_ok=True)
        with hw.DISPLAY.open("x") as f:
            f.write(hw.SETTINGS)
    if FULL:
        initial_irq = bridge_irq()
        require(hw.status()==WIDE, "unstable source before reload")
        since = time.monotonic()
    hw.ctl("daemon-reload")
    # The wide path already has the right EDID and a stable HDMI clock.
    # Mark both paths for a hardware reset during teardown, but prevent
    # an unnecessary hotplug/second acquisition before the wide session.
    hw.RESET.touch()
    if FULL:
        # Reloading the systemd override does not touch HDMI. Credit
        # elapsed time only if the same active mode and IRQ remain.
        elapsed = time.monotonic()-since if bridge_irq()==initial_irq and hw.status()==WIDE else 0
        hw.quiet(SIZE, max(.3, 1.5-elapsed), 6, precise=True)
        if elapsed and bridge_irq()!=initial_irq:
            hw.quiet(SIZE, 1.5, 6, precise=True)
        hw.event("ready-uyvy")
    else:
        reset_bridge()
        hw.ctl("restart","lt86102d")
        hw.quiet(SIZE,9,23)
    hw.load(False,wide=FULL)
    sp.run([ROOT/("grab"+SUFFIX),"yuv"],user="kvmd",group="kvmd",extra_groups=["video"],
           stdin=sp.DEVNULL,stdout=sp.DEVNULL,timeout=8,check=True)
    if FULL:
        epoch = prepare_wide()
    else:
        qualify_source(hw.wait(SIZE, "after-uyvy"))
        hw.program(restart_tx=True,grouped=True)
        d=hw.wait(SIZE,"programmed")
        require(d["tx"]==hw.RGB and d["avi"]==AVI and d["csc"]==[0,0]
                and hw.hardware("rgb")==hw.TARGET, "lost RGB mode")
        hw.quiet(SIZE,1.5,8)
        require(hw.hardware("settled")==hw.TARGET,"RGB clock changed")
    hw.load(True,wide=FULL)
    require("RGB888_1X24" in hw.fmt() and "'RGB3'" in hw.call("v4l2-ctl","-d","/dev/video0","--list-formats")
            and (FULL or hw.hardware("armed")==hw.TARGET) and hw.status()==SIZE, "RGB format unavailable")
    if FULL:
        require(bridge_irq() == epoch, "source changed while arming")
        return epoch
    return None


def serve(ceiling, epoch):
    # 'early' directs the regular paired server's input bridge to HID only.
    session.READY.touch(mode=0o644)
    hw.ctl("start",hw.MOON)
    require(not session.OWNER.exists() and session.READY.exists() and hw.status()==SIZE
            and hw.ctl("is-active",hw.MOON).strip()=="active", "RGB server failed")
    hw.event("stream-ready")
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
    require(hw.status()==SIZE and (bridge_irq()==epoch if FULL else hw.hardware("connected")==hw.TARGET)
            and session.lease()==key,"changed RGB input or session")
    rate=min(ceiling or 60000,key[1])
    notify("WATCHDOG=1\nSTATUS=RGB888 streaming Adaptive 4:4:4")
    last=None
    with sp.Popen([ROOT/("sender"+SUFFIX),"session444"], user="kvmd", group="kvmd", extra_groups=["video"],
                  cwd=session.STATE, stdin=sp.DEVNULL, stdout=sp.DEVNULL,
                  env={"RM10_RGB_KBPS":str(rate)}) as worker:
        try:
            while worker.poll() is None:
                time.sleep(.6)
                if session.lease()!=key or worker.poll() is not None:
                    break
                notify("WATCHDOG=1")
                require(int(THERMAL.read_text())<81000, "temperature")
                if FULL:
                    require(bridge_irq() == epoch, "HDMI re-locked during RGB")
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
    with wait_exclusive(BASE/"dvbm/picture","rb"):
        data,cap=validate_initial()
        hw.event("validated")
        PROJECTION.write_bytes(data)
        OWNED.write_bytes(OWNER_MODE)
        hw.ctl("stop",hw.MOON)
        hw.ACTIVE.touch()
        epoch = prepare()
        serve(cap, epoch)


def restore(final=False):
    if not OWNED.exists():
        # Start can fail after validating the profile but before taking ownership.
        PROJECTION.unlink(missing_ok=True)
        return
    # A refused second unit cannot tear down the other unit's lease.
    if OWNED.read_bytes()!=OWNER_MODE:
        return
    with wait_exclusive(BASE/"dvbm/picture","rb"):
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
    if FULL:
        hw.REGS += (0xA050,)
        hw.ORIGINAL=(0x23,0xfc,0,0x24,0x1e,0)
        hw.TARGET=(0x33,0,0,0x26,0x24,4)
    else:
        hw.TARGET=(0x22,*hw.TARGET[1:])
    STATE.mkdir(mode=0o700,exist_ok=True)
    require(STATE.lstat().st_uid==0 and STATE.lstat().st_mode & 0o7777==0o700 and not STATE.is_symlink(),"unsafe state")
    os.chdir(STATE)
    lock = exclusive if cmd == "start" else wait_exclusive
    with lock(hw.RUN.parent/"rm10-hevc-control.lock","a"):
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
