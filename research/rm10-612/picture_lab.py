"""One bounded capture in a dedicated, temporary 6.12 Moonlight test boot."""

from contextlib import ExitStack, nullcontext
import errno
import os
from pathlib import Path
import pwd
import resource
import signal
import stat
import subprocess as sp
import sys
import time
from line_lab import WAIT, LOW, SINK, check, defaults, setup, idle

ROOT = Path("/run/rm10-line")
PIPE = ROOT / "au"
PROBE = ROOT / "picture"


def reader():
    # The server creates the only reader after authenticated media setup.
    for _ in range(400):
        try:
            fd = os.open(PIPE, os.O_WRONLY | os.O_NONBLOCK | os.O_NOFOLLOW)
        except OSError as exc:
            if exc.errno != errno.ENXIO:
                raise
            time.sleep(0.05)
            continue
        os.set_blocking(fd, True)
        return fd
    raise TimeoutError("No reader")


def run(mode, count, refresh=False, oracle=False):
    limit = 432180 if mode == 23 and not oracle else 2000
    check(mode in range(24) and 60 <= count <= limit, "Test configuration")
    check(os.geteuid() == 0, "Need root for the capture controls")
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    check(not oracle or (mode in (22,23) and not refresh), "Invalid oracle")
    idle()
    native = mode >= 14
    check(not refresh or native, "Refresh requires native mode")
    gated = mode in (12, 15, 16, 17, 20, 21, 22)
    for p in ((ROOT, PROBE) if native else (ROOT, PROBE, PIPE)):
        st = p.lstat()
        check(st.st_uid == 0 and not st.st_mode & 0o022, "Unsafe lab path")
        if p == PIPE:
            check(
                stat.S_ISFIFO(st.st_mode)
                and stat.S_IMODE(st.st_mode) == 0o640
                and st.st_gid == pwd.getpwnam("kvmd").pw_gid,
                "Private FIFO required",
            )
        elif p == ROOT:
            check(stat.S_ISDIR(st.st_mode), "Need lab dir")
        else:
            check(stat.S_ISREG(st.st_mode), "Need test probe")
    timeout = 8 + count / 35
    if mode == 23 and count > 2000:
        # The capture is fixed at 59.94 Hz. Bound slow jobs even if the
        # client never disconnects or an encoder stops producing packets.
        timeout = 20 + count / 55
        from line_lab import guard_seconds
        check(float(Path("/proc/uptime").read_text().split()[0]) + timeout + 120 < guard_seconds(),
              "Capture would run into the rollback guard")
    child = dict(
        user="kvmd",
        group="kvmd",
        extra_groups=["video"],
        cwd=ROOT,
        stdin=sp.DEVNULL,
        check=True,
        timeout=timeout,
    )
    if mode >= 2 and mode not in (14, 19, 21, 23):
        sp.run([PROBE, "crop"], **child, env={})
    if mode == 21:
        from online_lab import qualify
        variant = qualify(int(os.environ.get("RM10_VARIANT", "0")))
    with (nullcontext(None) if native else os.fdopen(reader(), "wb", buffering=0)) as wire:
        try:
            with (
                setup(576 if gated or mode in (3, 4, 6, 7, 8, 9, 10, 11) else 0),
                WAIT.open() as wf,
                LOW.open() as lf,
                SINK.open() as df,
                ExitStack() as gate,
            ):
                descriptors = (wf.fileno(), lf.fileno(), df.fileno())
                if wire is not None:
                    descriptors += (wire.fileno(),)
                env = dict(
                    RM10_WAIT_FD=str(wf.fileno()),
                    RM10_LOW_FD=str(lf.fileno()),
                    RM10_DUMMY_FD=str(df.fileno()),
                )
                if os.environ.get("RM10_LAB_SOURCE") == "isp":
                    from isp_lab import mainpath
                    check(mode in (14,23), "Unsupported ISP mode")
                    knobs = Path("/sys/module")
                    check((knobs / "video_rkcif/parameters/rm10_wire").read_text().strip() == "2"
                          and (knobs / "video_rkisp/parameters/rm10_packed").read_text().strip() == "N",
                          "Need the validated 8-bit UYVY input")
                    env["RM10_ISP_MAINPATH"] = mainpath()
                if mode == 23:
                    check("RM10_ISP_MAINPATH" in env, "Physical ISP required")
                    from ids_stats import audit
                    proof = audit([ROOT / "negative.test", ROOT / "qualified.test"])
                    check(proof["qualified"], "Missing phase-matched VEPU qualification")
                    v = os.environ.get("RM10_LIVE_MODE", "69")
                    check(v in ("69","70"), "Unqualified live setting")
                    env["RM10_LIVE_MODE"] = v
                if gated or mode == 23:
                    node = Path("/dev/rm10-dvbm")
                    check(stat.S_ISCHR(node.lstat().st_mode), "DVBM gate missing")
                    g = gate.enter_context(node.open("rb", buffering=0))
                    env["RM10_GATE_FD"] = str(g.fileno())
                    descriptors += (g.fileno(),)
                if mode == 21:
                    env["RM10_PROVEN_VARIANT"] = str(variant)
                if native:
                    print("armed", file=sys.stderr, flush=True)
                target = "direct" if native else str(wire.fileno())
                args = [PROBE, str(mode), str(count), "verify" if oracle else target]
                if refresh:
                    args.append("refresh")
                sp.run(
                    args,
                    env=env,
                    pass_fds=descriptors,
                    **child,
                )
        finally:
            check(defaults(), "Capture controls were not restored")


if __name__ == "__main__":
    check(sys.argv[3:] in ([], ["refresh"], ["verify"]), "Unknown option")
    run(int(sys.argv[1]), int(sys.argv[2]), sys.argv[3:] == ["refresh"], sys.argv[3:] == ["verify"])
