"""Isolated VEPU511 online gate qualification. No pairing or boot changes."""

import os
from pathlib import Path
import stat
import subprocess as sp
import sys
import time

from line_lab import idle, check

ROOT = Path("/run/rm10-line")
SYNTH = ROOT / "synth"


def trial(path, variant=0, hold=0, monitor=False):
    idle()
    for file in (ROOT, SYNTH):
        st = file.lstat()
        check(st.st_uid == 0 and not st.st_mode & 0o022, "Unsafe lab file")
        check(stat.S_ISDIR(st.st_mode) if file == ROOT else stat.S_ISREG(st.st_mode),
              "Invalid lab file type")
    check(path in (1, 2, 5) and 0 <= variant <= 3, "Unknown probe")
    child = dict(user="kvmd", group="kvmd", extra_groups=["video"], cwd=ROOT,
                 stdin=sp.DEVNULL)
    camera = None
    if monitor:
        check(path in (1, 5), "Observe only")
        # No --stream-to, frame dump or userspace processing.
        camera = sp.Popen(["v4l2-ctl", "-d", "/dev/kvmd-video",
                           "--set-fmt-video=width=2304,height=1440,pixelformat=NV12",
                           "--stream-mmap=6", "--stream-count=150"], **child,
                          stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    try:
        if camera:
            time.sleep(0.35)
            check(camera.poll() is None, "No parallel CIF stream")
        for _ in range(5 if camera else 1):
            with open("/dev/rm10-dvbm", "rb", buffering=0) as gate:
                fd = gate.fileno()
                args = [SYNTH, str(fd), str(path), str(variant), str(hold)]
                r = sp.run(args, pass_fds=(fd,), env={}, timeout=5,
                           stdout=sp.PIPE, text=True, **child)
            print(r.stdout, end="", flush=True)
            r.check_returncode()
            proof = next(l for l in r.stdout.splitlines() if l.startswith("proof "))
            values = list(map(int, proof.split()[1:]))
            check(len(values) == 16 and values[-1] == 1, "Missing bit-exact output")
            if path == 2:
                start, ready, finish = values[6:9]
                check(values[3] and start + hold * 1_000_000 <= ready < finish,
                      "Consumer crossed the watermark")
        if camera:
            check(camera.poll() is None, "CIF exited during observations")
            check(camera.wait(timeout=5) == 0, "CIF capture failed")
    finally:
        if camera and camera.poll() is None:
            camera.terminate()
            camera.wait(timeout=5)


def qualify(variant):
    for hold in (17, 22):
        trial(2, variant, hold)
    return variant


if __name__ == "__main__":
    check(os.geteuid() == 0, "Lab controls need root")
    if sys.argv[1:] == ["observe"]:
        trial(5, monitor=True)
        trial(1, monitor=True)
    elif sys.argv[1:] == ["passive"]:
        trial(5)
    else:
        qualify(int(sys.argv[1]))
