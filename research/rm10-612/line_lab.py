"""Local runner on a separate RM10 test boot. No service, boot or power changes."""

import argparse
from contextlib import ExitStack, contextmanager
import os
from pathlib import Path
import resource
import signal
import subprocess as sp
import time

DEV = Path("/sys/class/video4linux/video0/device")
WAIT = DEV / "wait_line"
LOW = DEV / "low_latency"
SINK = DEV / "is_use_dummybuf"
PROBE = Path("/run/rm10-line/probe")


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def defaults():
    return (
        int(WAIT.read_text()) == 0
        and LOW.read_text().split() == ["0"] * 4
        and int(SINK.read_text()) == 0
    )


def guard_seconds():
    # The extended FIT uses a different, fixed init timer. A process
    # environment variable must never lift the original 20-minute bound.
    args = Path("/proc/cmdline").read_text().split()
    return 8400 if "rm10.soak=8400" in args else 1200


def idle():
    check(
        os.uname().release == "6.12.69-rm10-slice1"
        and "rm10.trial=612" in Path("/proc/cmdline").read_text().split(),
        "Requires the one-shot 6.12 lab image",
    )
    check(
        float(Path("/proc/uptime").read_text().split()[0]) < guard_seconds() - 150,
        "Too close to trial reboot",
    )
    check(
        sp.run(["fuser", "/dev/video0"], capture_output=True).returncode == 1,
        "Camera in use",
    )
    check(
        not Path("/proc/mpp_service/rkvenc0/sessions-info").read_text().strip(),
        "MPP in use",
    )
    check(not Path("/run/rm10-moonlight/state/hdmi.lease").exists(), "Active lease")
    check(
        sp.check_output(
            ["systemctl", "show", "kvmd", "-p", "ActiveState", "--value"], text=True
        ).strip()
        == "inactive",
        "Stop KVM in the isolated lab first",
    )
    check(
        int(Path("/sys/class/thermal/thermal_zone0/temp").read_text()) < 76500,
        "Temperature high",
    )
    check(defaults(), "Refusing to overwrite non-default capture settings")
    msg = sp.run(
        ["v4l2-ctl", "-d", "/dev/kvmd-video-subdev", "--query-dv-timings"],
        text=True,
        capture_output=True,
    ).stdout
    check(
        "Active width: 2304" in msg
        and "Active height: 1440" in msg
        and "progressive" in msg,
        "HDMI mode mismatch",
    )


@contextmanager
def setup(wait):
    idle()
    with ExitStack() as stack:
        if wait:
            for knob, new, old in [
                (SINK, "1", "0"),
                (LOW, "1 0 0 0", "0 0 0 0"),
                (WAIT, str(wait), "0"),
            ]:
                stack.callback(knob.write_text, old)
                knob.write_text(new)
                check(knob.read_text().split() == new.split(), "Setting rejected")
        yield


def run(args):
    check(os.getuid() == 0, "Runner needs root for sysfs. Capture runs as kvmd.")
    check(1 <= args.count <= 35 and 1 <= args.frames <= 2000, "Invalid trial length")
    if args.line:
        check(
            300 <= args.line <= 1312 and args.mode not in (4, 6),
            "Invalid early line mode",
        )
    else:
        check(args.mode in (0, 4, 6), "Need an early line")
    if args.mode in (0, 4, 6):
        check(args.top == 0, "Unexpected upper band")
    else:
        check(
            args.top >= 160 and not args.top % 32 and args.line >= args.top + 96,
            "Invalid band size",
        )
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    child = dict(
        user="kvmd",
        group="kvmd",
        extra_groups=["video"],
        cwd=PROBE.parent,
        timeout=8 + args.frames / 35,
    )
    if args.mode == 7:
        idle()
        sp.run(
            [PROBE, "crop", str(args.top)],
            **child,
            env={},
            check=True,
            stdout=sp.DEVNULL,
        )
    for attempt in range(args.count):
        try:
            with (
                setup(args.line),
                WAIT.open() as wf,
                LOW.open() as lf,
                SINK.open() as df,
            ):
                fields = [args.frames, args.line, args.top, args.mode]
                env = dict(
                    RM10_DUMMY_FD=str(df.fileno()),
                    RM10_WAIT_FD=str(wf.fileno()),
                    RM10_LOW_FD=str(lf.fileno()),
                )
                sp.run(
                    [PROBE, *map(str, fields)],
                    env=env,
                    pass_fds=(wf.fileno(), lf.fileno(), df.fileno()),
                    **child,
                    check=True,
                )
        finally:
            check(defaults(), "Capture controls are not at defaults")
        time.sleep(0.06 + 0.0017 * (attempt % 9))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("count", type=int)
    p.add_argument("frames", type=int)
    p.add_argument("line", type=int)
    p.add_argument("top", type=int)
    p.add_argument("mode", type=int, choices=range(8))
    run(p.parse_args())
