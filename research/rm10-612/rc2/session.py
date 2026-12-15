#!/usr/bin/python3 -I
"""Systemd supervisor for the single validated ISP35 to VEPU511 path."""
from contextlib import ExitStack, contextmanager
import fcntl
import os
from pathlib import Path
import pwd
import re
import stat
import subprocess as sp
import sys
import time

ROOT = Path(__file__).resolve().parent
DV = ROOT / "dvbm"
sys.path.insert(0, str(DV))
import isp_lab
from line_lab import WAIT, LOW, SINK, check, defaults
from ids_stats import audit, BoundarySample, undersampled

CONFIG = Path("/userdata/system/rm10-hevc")
RUN = Path("/run/rm10-moonlight")
STATE = RUN / "state"
READY = RUN / "early"
OWNER = RUN / "isp-owner"
WIRE = Path("/sys/module/video_rkcif/parameters/rm10_wire")
PACK = Path("/sys/module/video_rkisp/parameters/rm10_packed")
CHILD = dict(user="kvmd", group="kvmd", extra_groups=["video"], cwd=DV)


def lease(now=None):
    """Accept only the fresh, private file and socket published by direct.rs."""
    try:
        user = pwd.getpwnam("kvmd").pw_uid
        with os.fdopen(os.open(STATE / "hdmi.lease", os.O_RDONLY | os.O_NOFOLLOW |
                               os.O_NONBLOCK), "rb", buffering=0) as f:
            s = os.fstat(f.fileno())
            age = (time.time_ns() if now is None else now) - s.st_mtime_ns
            if not (stat.S_ISREG(s.st_mode) and s.st_uid == user and s.st_nlink == 1
                    and s.st_size == 4 and not s.st_mode & 0o077 and 0 <= age < 750000000):
                return None
            data = f.read(5)
            rate = int.from_bytes(data, "little")
            sock = (STATE / f"au-{s.st_ino}.sock").lstat()
            if (len(data) == 4 and 1000 <= rate <= 60000 and stat.S_ISSOCK(sock.st_mode)
                    and sock.st_uid == user and not sock.st_mode & 0o077):
                return s.st_ino, rate
    except OSError:
        pass
    return None


def valid_timing(text):
    return (bool(re.search(r"Active width:\s+2304\b", text))
            and bool(re.search(r"Active height:\s+1440\b", text))
            and "progressive" in text
            and bool(re.search(r"\((?:59\.9\d|60\.00) frames per second\)", text)))


def preflight():
    check(os.uname().release == "6.12.69-rm10-slice1", "Wrong kernel")
    check(os.geteuid() == 0 and defaults(), "Busy controls")
    check(sp.run(["fuser", "/dev/video0"], capture_output=True, timeout=2).returncode == 1,
          "CIF busy")
    check(not Path("/proc/mpp_service/rkvenc0/sessions-info").read_text().strip(), "MPP busy")
    check(int(Path("/sys/class/thermal/thermal_zone0/temp").read_text()) < 76500, "Hot device")
    check(PACK.read_text().strip() == "N", "Unexpected pixel packing")
    check(stat.S_ISCHR(Path("/dev/rm10-dvbm").lstat().st_mode), "No hardware gate")
    text = sp.check_output(["v4l2-ctl", "-d", "/dev/kvmd-video-subdev", "--query-dv-timings"],
                           text=True, timeout=2)
    check(valid_timing(text), "Need 2304x1440 progressive 60 Hz")
    return isp_lab.mainpath()


@contextmanager
def exclusive():
    with (DV / "picture").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        node = preflight()
        check(WIRE.read_text().strip() == "0", "Non-default CIF route")
        try:
            OWNER.touch(mode=0o600)
            WIRE.write_text("2")
            check(WIRE.read_text().strip() == "2", "CIF routing failed")
            yield node, lock.fileno()
        finally:
            WIRE.write_text("0")
            OWNER.unlink(missing_ok=True)


def proof(variant):
    check(variant in (68, 27), "Invalid control")
    isp_lab.ROOT = DV
    isp_lab.CHILD.update(cwd=DV)
    os.environ["RM10_ID_START"] = str(variant)
    os.environ["RM10_ID_COUNT"] = "1"
    isp_lab.run("ids", check_idle=preflight)


def issue(code):
    if code:
        (RUN / "issue").write_text(code)
    else:
        (RUN / "issue").unlink(missing_ok=True)


def qualify():
    READY.unlink(missing_ok=True)
    if (CONFIG / "mode").read_text().strip() != "dvbm":
        return
    issue("checking")
    started = time.monotonic()
    for attempt in range(3):
        try:
            check(not (STATE / "hdmi.lease").exists(), "Viewer connected")
            qualify_pair()
            check(not (STATE / "hdmi.lease").exists(), "Viewer connected")
            break
        except ValueError as error:
            transient = isinstance(error, BoundarySample) or str(error) == "missed repair deadline"
            if not transient or attempt == 2 or time.monotonic() - started > 18:
                raise
            print(f"{error}, discarding both proofs (attempt {attempt+1})", flush=True)
            time.sleep(1.0 + attempt)
    issue(None)
    READY.touch(mode=0o644)
    print("DVBM phase and producer identity verified", flush=True)


def qualify_pair():
    with exclusive():
        results = []
        for variant in (68, 27):
            path = RUN / f"proof-{variant}"
            with path.open("wb") as output:
                sp.run([sys.executable, "-I", "-B", __file__, str(variant)],
                       stdout=output, check=True, timeout=15)
            results.append(path)
        report = audit(results)
        if undersampled(report):
            raise BoundarySample("Too few progress samples")
        check(report["qualified"], "Hardware identity test failed")
        edges = [r["phase"] for r in report["trials"] if r.get("verified_end")]
        if edges:
            print("DVBM frame boundary confirmed by VEPU at test phases", *edges, flush=True)


def serve(key):
    with exclusive() as (node, lock), ExitStack() as stack:
        if lease() != key:
            return
        env = dict(RM10_ISP_MAINPATH=node, RM10_LIVE_MODE="69", RM10_SESSION_KBPS=str(key[1]))
        descriptors = [lock]
        for name, path in [("WAIT", WAIT), ("LOW", LOW), ("DUMMY", SINK),
                           ("GATE", Path("/dev/rm10-dvbm"))]:
            f = stack.enter_context(path.open("rb", buffering=0))
            env[f"RM10_{name}_FD"] = str(f.fileno())
            descriptors.append(f.fileno())
        output = sp.DEVNULL
        # Root-only, one connection. Store counters in RAM only.
        request = RUN / "measure"
        trace = request.exists()
        if trace:
            request.unlink()
            env["RM10_SESSION_TRACE"] = "1"
            output = stack.enter_context((RUN / "session.rows").open("wb"))
        print("DVBM start", *key, flush=True)
        with sp.Popen([DV / "picture", "23", "0", "direct"], env=env, pass_fds=descriptors,
                      stdin=sp.DEVNULL, stdout=output, **CHILD) as worker:
            try:
                while worker.poll() is None:
                    if lease() != key:
                        worker.wait(timeout=2)
                        break
                    if trace and output.tell() > 12 * 1024 * 1024:
                        raise RuntimeError("Diagnostic trace limit")
                    time.sleep(0.15)
                if worker.returncode == 75:
                    return "late"
                check(worker.returncode == 0 and lease() != key, "ISP stopped before disconnect")
            finally:
                if worker.poll() is None:
                    worker.kill()
        print("DVBM released", flush=True)


def wait_idle():
    # Let the normal KVMD capture unwind. Do not restart the server or
    # change the path under a viewer, even if the lease has gone stale.
    idle = 0
    while (CONFIG / "mode").read_text().strip() == "dvbm":
        if (STATE / "hdmi.lease").exists():
            idle = 0
        else:
            idle += 1
            if idle >= 16:
                return True
        time.sleep(1)
    return False


def monitor():
    recovered = False
    while READY.is_file():
        key = lease()
        if key:
            if serve(key) == "late":
                READY.unlink(missing_ok=True)
                issue("late")
                print("Late DVBM frame, falling back until idle", flush=True)
                if recovered or not wait_idle():
                    return
                recovered = True
                qualify()
        else:
            time.sleep(0.05)


def reset():
    READY.unlink(missing_ok=True)
    # Also executed by systemd after a forced stop of the entire ISP cgroup.
    # Only undo a route we set. Never change the route while web capture owns it.
    if OWNER.exists():
        with (DV / "picture").open("rb") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            if WIRE.read_text().strip() == "2":
                WIRE.write_text("0")
            OWNER.unlink()


def main(cmd):
    if cmd in ("68", "27"):
        proof(int(cmd))
    elif cmd in ("qualify", "watch"):
        try:
            (qualify if cmd == "qualify" else monitor)()
        except Exception as error:
            READY.unlink(missing_ok=True)
            issue("busy" if isinstance(error, BlockingIOError) or str(error) == "CIF busy"
                  else "timing" if str(error).startswith("Need 2304")
                  else "proof" if cmd == "qualify" else "stream")
            print("Completed-frame fallback:", error, flush=True)
    elif cmd == "reset":
        reset()
    else:
        raise SystemExit(2)


if __name__ == "__main__":
    main(sys.argv[1])
