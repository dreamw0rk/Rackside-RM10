#!/usr/bin/python3
"""Short-lived RC2.4 RGB888 test. All markers live on tmpfs.
Use only on the exact verified build with rollback timer already active.
"""

import fcntl
import hashlib
import json
import os
import re
import resource
import subprocess as sp
import sys
import time
from pathlib import Path as P

HERE = P(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import chart
import lt_read as lt

RUN = P("/run/rm10-moonlight")
DISPLAY = P("/run/systemd/system/lt86102d.service.d/99-rm10-rgbtest.conf")
SETTINGS = "[Service]\nExecStart=\nExecStart=/usr/sbin/lt86102d -H -p /userdata/system/kvmd/privacy -w /run/kvmd/ustreamer.sock\n"
MOD = P("/sys/module/rm10_rgb")
MOON = "rm10-moonlight.service"
BRIDGE = "/dev/v4l-subdev2"
TOOL = "/usr/bin/i2ctransfer"
ACTIVE = P("moon-stopped")
DIRTY = P("lt-dirty")
RESET = P("needs-lock")
LOADED = P("module-in-use")
PROFILE = "1 0 9 30 150 5000 0 2304x1440"
ORIG = (1, 1)
NORMAL = (0x1E, 0x24)
RGB = (0x24, 0x26)


def event(tag, **d):
    print(json.dumps(dict(t=round(time.monotonic(), 3), stage=tag, **d)), flush=True)


def require(ok, msg):
    if not ok:
        raise RuntimeError(msg)


def call(*args, timeout=8):
    return sp.run(
        args, stdin=sp.DEVNULL, stdout=sp.PIPE, timeout=timeout, check=True, text=True
    ).stdout


def ctl(*args):
    return call("systemctl", *args, timeout=35)


def ready():
    return (
        not (RUN / "state/hdmi.lease").exists()
        and not (RUN / "isp-owner").exists()
        and sp.run(
            ["fuser", "/dev/video0", "/dev/video11", "/dev/video12"],
            capture_output=True,
            timeout=3,
        ).returncode
        == 1
    )


def status():
    data = call("v4l2-ctl", "-d", BRIDGE, "--query-dv-timings")
    require(
        "progressive" in data and re.search(r"\((59\.9\d|60\.00) frames", data),
        "not 60p",
    )
    return tuple(
        int(re.search("Active " + x + r":\s+(\d+)", data)[1])
        for x in ["width", "height"]
    )


def fmt():
    return call("v4l2-ctl", "-d", BRIDGE, "--get-subdev-fmt", "pad=0")


def snapshot(label="", *, reader=None):
    # Avoid reading timing scratch space during lock. No DPHY / PLL writes.
    fields = lt.CONTROL + (
        (0x022E, 1),
        (0x0237, 1),
        (0xC071, 4),
        (0xA050, 1),
        (0xA055, 1),
    )
    v = (reader or lt.transfer)(TOOL, fields)
    require(
        v[0] == bytes.fromhex("1605") and v[1][:5] == lt.VERSION, "wrong silicon/fw"
    )
    nums = [int.from_bytes(a, "big") for a in v]
    d = {
        "lock": v[1][-1],
        "wh": tuple(nums[2:4]),
        "tx": tuple(nums[4:6]),
        "mode": tuple(nums[6:8]),
        "avi": v[8].hex(),
        "csc": nums[9:],
    }
    if label:
        event(label, **d)
    return d


def verified(d, wh):
    return d["lock"] == 85 and d["wh"] == wh


def quiet(wh, seconds, limit=23, *, precise=False, unchanged=None):
    since = None
    until = time.monotonic() + limit
    while time.monotonic() < until:
        if not precise:
            time.sleep(0.3)
        if unchanged is not None and not unchanged():
            return False
        try:
            ok = status() == wh
        except (ValueError, OSError, RuntimeError, sp.SubprocessError):
            ok = False
        if not ok:
            since = None
        elif since is None:
            since = time.monotonic()
        elif time.monotonic() >= since + seconds:
            return
        if precise:
            # Query immediately and align the last sample with the deadline.
            # A failed sample invalidates the entire accumulated interval.
            remaining = seconds if since is None else since + seconds - time.monotonic()
            time.sleep(max(0, min(.3, remaining)))
    raise RuntimeError("no stable HDMI timing")


def wait(wh, label, secs=15):
    quiet(wh, 3.8 if label in ("before", "restored", "locked") else 0.55, secs + 7)
    d = snapshot(label)
    if (
        label in ("restored", "known-chart")
        and verified(d, wh)
        and d["tx"] == NORMAL
        and d["mode"] != ORIG
    ):
        quiet(wh, 1.2, 4)
        d = snapshot(label + "-settled")
    require(verified(d, wh), "unstable signal " + label)
    return d


# Vendor v3.bin run with PB1=12, PB3=04 and 148497 kHz. No writable
# XDATA, firmware, flash or EDID programming. Optional TX relock is separate.
REGS = (0xB041, 0xA055, 0xA057, 0xC217, 0xC212)
ORIGINAL = (0x18, 0xEC, 0, 0x24, 0x1E)
TARGET = (0x23, 0, 3, 0x26, 0x24)


def hardware(label, *, reader=None):
    fields = (
        (0xB03A, 2),
        (0xB03E, 4),
        (0xA050, 1),
        (0xA055, 1),
        (0xA057, 1),
        (0xC217, 1),
        (0xC212, 1),
    )
    data = (reader or lt.transfer)(TOOL, fields)
    mode = tuple(block[-1] for block in [data[1], *data[3:]])
    # Full-range HDMI needs a distinct CSC control. Include it in the
    # checked, reversible profile instead of ignoring a prefix mismatch.
    wide = 0xA050 in REGS
    if wide:
        mode += (data[2][0],)
    event(
        label, prefix=(data[0] + data[1][:3] + data[2]).hex(), profile=bytes(mode).hex()
    )
    require(
        data[0] + data[1][:3] == bytes.fromhex("3801101010") and (wide or data[2] == b"\0"),
        "clock/CSC do not match",
    )
    return mode


# One bounded restart of the bridge TX clock, from the v3 routine immediately
# following B041 (0x0f70..0x0ffe). Never enter its frequency-meter routine.
def clock_state(label):
    items = lt.transfer(TOOL, ((0x900F, 1), (0xB044, 1), (0xB81E, 1), (0xB8B0, 1)))
    values = tuple(v[0] for v in items)
    event(label, clock=bytes(values).hex())
    ctrl, cfg, cal, state = values
    require(
        ctrl == 0xFF and cfg & 0x40 and cal == 3 and state & 0x10,
        "unexpected clock state",
    )
    return cfg


def transfer_pairs(pairs, *, close=True):
    args = lt.gate(True)
    last = None
    for reg, val in pairs:
        if reg >> 8 != last:
            last = reg >> 8
            args += lt.write_pair(0xFF, last)
        args += lt.write_pair(reg & 255, val)
    try:
        call(TOOL, "-f", "-y", "1", *args, *(lt.gate(False) if close else ()), timeout=3)
    except BaseException:
        call(TOOL, "-f", "-y", "1", *lt.gate(False), timeout=3)
        raise


def relock(cfg, *, grouped=False):
    require(
        ACTIVE.exists()
        and DIRTY.exists()
        and RESET.exists()
        and not MOD.exists()
        and cfg & 0x40
        and ready(),
        "TX relock not armed",
    )
    # Never return register access to the firmware with a half-applied
    # reset or calibration pulse. The final restore closes each group.
    # Preserve the original lab sequencing unless explicitly requested.
    # The supervised HD path only needs the PLL control. Toggling 900F
    # as in the lab protocol can trigger HDMI re-detection.
    down = [] if grouped else [(0x900F, 0xDF)]
    up = [] if grouped else [(0x900F, 0xFF)]
    try:
        transfer_pairs(down + [(0xB044, cfg & 0xBF)], close=not grouped)
        time.sleep(0.001)
    finally:
        transfer_pairs(up + [(0xB044, cfg)])
    time.sleep(0.1)
    if grouped:
        require(clock_state("clock-after") == cfg, "clock control changed")
        return
    try:
        for v in (0, 1):
            transfer_pairs([(0xB81E, v)], close=not grouped)
            time.sleep(0.01)
    finally:
        transfer_pairs([(0xB81E, 3)])
    time.sleep(0.1)
    require(clock_state("clock-after") == cfg, "clock control changed")


def program(revert=False, restart_tx=False, *, grouped=False):
    require(
        RESET.exists() and ACTIVE.exists() and not MOD.exists() and ready(), "not armed"
    )
    require(DIRTY.exists() == revert, "invalid rollback state")
    if not revert:
        require(
            hardware("physical-original") == ORIGINAL, "unexpected physical settings"
        )
        if restart_tx:
            cfg = clock_state("clock-before")
        DIRTY.touch(exist_ok=False)
    pairs = list(zip(REGS, ORIGINAL if revert else TARGET))
    if revert:
        transfer_pairs(reversed(pairs))
    elif restart_tx and grouped and 0xA050 in REGS:
        # 2304x1440: one uninterrupted I2C transaction. Preserve both the
        # original TX clock control and the calibrated B81E across the change.
        transfer_pairs(pairs)
        time.sleep(0.1)
        require(clock_state("clock-after") == cfg, "clock control changed")
    elif restart_tx:
        transfer_pairs(pairs[:1])
        require(
            hardware("divider-readback") == TARGET[:1] + ORIGINAL[1:],
            "divider did not latch",
        )
        relock(cfg, grouped=grouped)
        transfer_pairs(pairs[1:])
    else:
        transfer_pairs(pairs)
    time.sleep(0.08)
    require(
        hardware("physical-revert" if revert else "physical-readback")
        == (ORIGINAL if revert else TARGET),
        "physical readback mismatch",
    )


def display():
    require(
        not DISPLAY.exists()
        and not ctl("show", "lt86102d", "-p", "DropInPaths", "--value").strip(),
        "display override present",
    )
    DISPLAY.parent.mkdir(exist_ok=True)
    with DISPLAY.open("x") as f:
        f.write(SETTINGS)
    ctl("daemon-reload")
    ctl("restart", "lt86102d")


def release_capture():
    import pwd
    import stat

    lease = RUN / "state/hdmi.lease"
    for _ in range(30):
        if ready():
            return
        time.sleep(0.6)
        if not lease.exists():
            continue
        st = lease.lstat()
        if time.time() - st.st_mtime > 2:
            require(
                stat.S_ISREG(st.st_mode)
                and st.st_uid == pwd.getpwnam("kvmd").pw_uid
                and st.st_size == 4
                and ctl("show", MOON, "-p", "ActiveState", "--value").strip()
                == "inactive",
                "not an expired Moonlight lease",
            )
            lease.rename(P("expired-" + str(st.st_ino)))


def delayed_restore():
    if P("lab-server").exists():
        import sync444

        sync444.stop(sys.modules[__name__])
    if LOADED.exists():
        if MOD.exists():
            call("rmmod", "rm10_rgb")
        require(not MOD.exists() and "UYVY8_2X8" in fmt(), "module restore")
        LOADED.unlink()
    if DIRTY.exists():
        try:
            program(True)
        except (RuntimeError, OSError, ValueError, sp.SubprocessError) as e:
            event("reset-needed", reason=str(e)[:84])
        DIRTY.unlink()
    if DISPLAY.exists():
        require(DISPLAY.read_text() == SETTINGS, "changed display settings")
        RESET.touch()
        DISPLAY.unlink()
        ctl("daemon-reload")
    if RESET.exists():
        # Reset just the LT after a mode change to clear all volatile state.
        require(not MOD.exists() and ready(), "bridge in use during reset")
        LOADED.touch(exist_ok=False)
        call("insmod", str(HERE / "rm10_rgb.ko"), "reset_bridge=1")
        call("rmmod", "rm10_rgb")
        LOADED.unlink()
        event("reset-bridge")
        ctl("restart", "lt86102d")
        RESET.unlink()
    if ACTIVE.exists():
        wh = tuple(json.loads(P("wh.json").read_text()))
        try:
            d = wait(wh, "restored", 20)
            require(
                d["mode"] == ORIG and d["tx"] == NORMAL and "UYVY8_2X8" in fmt(),
                "restore check",
            )
            quiet(wh, 3, 12)
            call(
                "v4l2-ctl",
                "-d",
                "/dev/video0",
                "--set-fmt-video=width=%d,height=%d,pixelformat=UYVY" % wh,
            )
        finally:
            ctl("start", MOON)
        require((RUN / "video").read_text().strip() == PROFILE, "profile changed")
        ctl("is-active", "--quiet", MOON)
        ACTIVE.unlink()
        event("services-restored", early=(RUN / "early").exists())


edge_mask = 0


def capture(rgb):
    global edge_mask
    require(ready(), "CIF busy")
    for attempt in range(2):
        log = sp.run(
            [str(HERE / "grab"), "rgb" if rgb else "yuv"],
            user="kvmd",
            group="kvmd",
            extra_groups=["video"],
            stdin=sp.DEVNULL,
            stdout=sp.PIPE,
            timeout=8,
        )
        if not log.returncode:
            break
        if attempt:
            raise RuntimeError("no valid DMA frames")
        quiet((1920, 1080), 3.0, 10)
    if rgb:
        for y in (41, 130, 131, 400, 675, 950, 1041):
            line = log.stdout[y * 5760 : (y + 1) * 5760]
            from collections import Counter

            counts = Counter(line[i : i + 3] for i in range(0, 5760, 3))
            runs = [
                i // 3 for i in range(3, 5760, 3) if line[i - 3 : i] != line[i : i + 3]
            ]
            event(
                "packing",
                row=y,
                levels=len(counts),
                lengths=[n for _, n in counts.most_common(8)],
                edges=len(runs),
                first=runs[:12],
                last=runs[-3:],
            )
    score = (
        chart.validate(log.stdout, rgb, rails=True)
        if P("rail-profile").exists()
        else chart.check(log.stdout, rgb)
    )
    event("chart", **score)
    if not rgb and P("rail-profile").exists():
        # Count luma exceptions in the same small area *before* RGB enable.
        anomalies = []
        for y in range(1077, 1080):
            for x in range(874, 883):
                row = y * 3840
                if (
                    abs(
                        log.stdout[row + 2 * x + 1] - log.stdout[row + 2 * (x - 64) + 1]
                    )
                    > 4
                ):
                    anomalies.append((x, y))
        edge_mask = sum(1 << ((y - 1077) * 9 + x - 874) for x, y in anomalies)
        event("uyvy-edge", mismatches=anomalies)
    if rgb:
        # A later autonomous PLL reset is a stability failure, separate from
        # the identity of the already acquired and fully validated chart.
        with P("test.rgb").open("xb") as f:
            f.write(log.stdout)
        event(
            "saved",
            bytes=len(log.stdout),
            sha256=hashlib.sha256(log.stdout).hexdigest(),
        )
        d = snapshot("after-rgb")
        stable = (
            verified(d, (1920, 1080))
            and d["tx"] == RGB
            and hardware("after-frame") == TARGET
        )
        event("post-frame-stability", stable=stable)
        require(stable, "format changed after chart capture")


def load(active, *, wide=False):
    require(not MOD.exists() and ready(), "module or capture busy")
    LOADED.touch()
    call("insmod", str(HERE / "rm10_rgb.ko"), "active=" + str(int(active)), *(["wide=1"] if wide else []))
    require(MOD.exists(), "insmod failed")
    if not active:
        call("rmmod", "rm10_rgb")
        LOADED.unlink()
        event("module-dry-ok")


def switch_on_chart(restart_tx):
    started = time.monotonic()
    for attempt in range(3):
        for i in range(3):
            try:
                capture(False)
                break
            except ValueError as err:
                event("no-chart", reason=str(err))
                if i == 2:
                    raise
                time.sleep(0.8)
        d = wait((1920, 1080), "known-chart")
        require(
            d["tx"] == NORMAL
            and d["mode"] == ORIG
            and int(d["avi"][:2], 16) & 0x60 == 0
            and ready(),
            "unstable",
        )
        require(
            d["avi"] == "12280410" and d["csc"] == [0, 236], "unmodelled colorimetry"
        )
        require(hardware("physical-check") == ORIGINAL, "unmodelled register state")
        RESET.touch()
        if restart_tx:
            program(restart_tx=True)
        else:
            program()
        d = wait((1920, 1080), "programmed")
        if d["tx"] == RGB and d["avi"] == "12280410" and d["csc"] == [0, 0]:
            require(hardware("physical-active") == TARGET, "unstable after change")
            return
        # A relock can restore the original profile in the bridge firmware.
        # Only a complete automatic rollback permits a second attempt.
        if (
            restart_tx
            and attempt < 2
            and time.monotonic() - started < 18
            and d["tx"] == NORMAL
            and d["mode"] == ORIG
            and d["avi"] == "12280410"
            and d["csc"] == [0, 236]
            and ready()
            and hardware("firmware-reverted") == ORIGINAL
        ):
            clock_state("clock-reverted")
            DIRTY.unlink()
            event("retry-after-relock", attempt=attempt + 1)
            quiet((1920, 1080), 2, 5)
            continue
        raise RuntimeError("format lost")
    raise RuntimeError("relock limit")


def run(edid, restart_tx=False, marker_test=False, desktop=False):
    require(
        ctl("is-active", MOON).strip() == "active" and ready() and not MOD.exists(),
        "active viewer or server off",
    )
    require(
        ctl("is-active", "rm10-rgb-recover.timer").strip() == "active",
        "rollback timer missing",
    )
    require((RUN / "video").read_text().strip() == PROFILE, "unexpected profile")
    require(
        P("/sys/bus/i2c/devices/3-0038/hdmi_out").read_text().strip() == "disconnected",
        "loop-out active",
    )
    require(
        not any(
            p.exists() for p in (LOADED, DIRTY, DISPLAY, ACTIVE, RESET, P("test.rgb"))
        ),
        "unclean state",
    )
    wh = status()
    require(wh == ((2304, 1440) if edid else (1920, 1080)), "wrong initial geometry")
    P("wh.json").write_text(json.dumps(wh))
    ACTIVE.touch()
    try:
        ctl("stop", MOON)
        if marker_test:
            release_capture()
        require(
            ready()
            and P("/sys/module/video_rkcif/parameters/rm10_wire").read_text().strip()
            == "0",
            "busy",
        )
        require("UYVY8_2X8" in fmt(), "unexpected startup mode")
        if edid:
            display()
        quiet((1920, 1080), 4, 23)
        load(False)
        # Give the source time to finish renegotiating after the EDID change.
        # Readback and strict per-frame checks are still required.
        if marker_test and P("rgb-mode").is_file():
            quiet((1920, 1080), 8, 17)
        else:
            quiet((1920, 1080), 3, 12)
        switch_on_chart(restart_tx)
        load(True)
        require("RGB888_1X24" in fmt(), "mbus did not switch")
        formats = call("v4l2-ctl", "-d", "/dev/video0", "--list-formats")
        event("cif", rgb3="'RGB3'" in formats)
        require("'RGB3'" in formats, "missing RGB3")
        if marker_test:
            import sync444

            sync444.verify(sys.modules[__name__], desktop=desktop)
            return
        for i in range(3):
            try:
                capture(True)
                break
            except ValueError as err:
                event("no-rgb-chart", reason=str(err))
                if i == 2:
                    raise
                time.sleep(0.25)
    finally:
        delayed_restore()


def main():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    os.umask(0o077)
    require(
        HERE == P("/run/rm10-rgb-lab") and os.uname().release == "6.12.69-rm10-slice1",
        "not RC2.4",
    )
    require(
        hashlib.sha256(P("/sys/kernel/notes").read_bytes()).hexdigest()
        == "3e31fe4a4fa61de5f4e4193c0e56aa9543c33bec817bc3e3b0b2e1fa8550f072",
        "kernel mismatch",
    )
    global TOOL
    TOOL = lt.identify()[0]
    os.chdir(HERE)
    require(
        os.stat(HERE).st_uid == 0 and not os.stat(HERE).st_mode & 0o022,
        "insecure lab directory",
    )
    require(
        len(sys.argv) == 2
        and sys.argv[1]
        in ("restore", "edid", "manual", "edid-relock", "markers", "desktop"),
        "choose action",
    )
    with P("lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if sys.argv[1] == "restore":
            delayed_restore()
        else:
            marker_test = sys.argv[1] in ("markers", "desktop")
            if marker_test:
                global TARGET
                profile = P("rail-profile").read_text().strip()
                require(profile in ("23", "22", "21"), "unknown lab TX multiplier")
                if sys.argv[1] == "desktop":
                    require(
                        profile == "22"
                        and P("single-open").is_file()
                        and P("measure-moonlight").is_file(),
                        "desktop requires live profile 22",
                    )
                TARGET = (int(profile, 16), *TARGET[1:])
                event("multiplier", value=profile)
            else:
                require(not P("rail-profile").exists(), "marker mode required")
            run(
                sys.argv[1] != "manual",
                sys.argv[1] in ("edid-relock", "markers", "desktop"),
                marker_test,
                sys.argv[1] == "desktop",
            )


if __name__ == "__main__":
    main()
