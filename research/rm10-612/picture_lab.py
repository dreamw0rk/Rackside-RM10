"""One bounded capture in a dedicated, temporary 6.12 Moonlight test boot."""

from contextlib import ExitStack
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


def run(mode, count):
    check(mode in range(14) and 60 <= count <= 2000, "Test configuration")
    check(os.geteuid() == 0, "Need root for the capture controls")
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    idle()
    for p in (ROOT, PROBE, PIPE):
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
    child = dict(
        user="kvmd",
        group="kvmd",
        extra_groups=["video"],
        cwd=ROOT,
        stdin=sp.DEVNULL,
        check=True,
        timeout=8 + count / 35,
    )
    if mode >= 2:
        sp.run([PROBE, "crop"], **child, env={})
    with os.fdopen(reader(), "wb", buffering=0) as wire:
        try:
            with (
                setup(576 if mode in (3, 4, 6, 7, 8, 9, 10, 11, 12) else 0),
                WAIT.open() as wf,
                LOW.open() as lf,
                SINK.open() as df,
                ExitStack() as gate,
            ):
                descriptors = (wf.fileno(), lf.fileno(), df.fileno(), wire.fileno())
                env = dict(
                    RM10_WAIT_FD=str(wf.fileno()),
                    RM10_LOW_FD=str(lf.fileno()),
                    RM10_DUMMY_FD=str(df.fileno()),
                )
                if mode == 12:
                    node = Path("/dev/rm10-dvbm")
                    check(stat.S_ISCHR(node.lstat().st_mode), "DVBM gate missing")
                    g = gate.enter_context(node.open("rb", buffering=0))
                    env["RM10_GATE_FD"] = str(g.fileno())
                    descriptors += (g.fileno(),)
                sp.run(
                    [PROBE, str(mode), str(count), str(wire.fileno())],
                    env=env,
                    pass_fds=descriptors,
                    **child,
                )
        finally:
            check(defaults(), "Capture controls were not restored")


if __name__ == "__main__":
    run(int(sys.argv[1]), int(sys.argv[2]))
