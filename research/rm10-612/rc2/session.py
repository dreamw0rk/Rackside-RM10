#!/usr/bin/python3 -I
"""Systemd supervisor for the single validated ISP35 to VEPU511 path."""
from contextlib import ExitStack, contextmanager
import fcntl
import os
from pathlib import Path
import pwd
import re
import stat
import struct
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


LEASE_MAGIC = 0x524D3130


def lease(now=None):
    """Accept only the fresh, private file and socket published by direct.rs."""
    try:
        user = pwd.getpwnam("kvmd").pw_uid
        with os.fdopen(os.open(STATE / "hdmi.lease", os.O_RDONLY | os.O_NOFOLLOW |
                               os.O_NONBLOCK), "rb", buffering=0) as f:
            s = os.fstat(f.fileno())
            if not (stat.S_ISREG(s.st_mode) and s.st_uid == user and s.st_nlink == 1
                    and s.st_size in (4, 16) and not s.st_mode & 0o077):
                return None
            data = f.read(17)
            if len(data) != s.st_size:
                return None
            if s.st_size == 16:
                rate, magic, stamp = struct.unpack("<IIQ", data)
                mono = time.monotonic_ns() if now is None else now
                if magic != LEASE_MAGIC or not (0 <= mono - stamp < 750000000):
                    return None
            else:
                age = (time.time_ns() if now is None else now) - s.st_mtime_ns
                if not (0 <= age < 750000000):
                    return None
                rate = int.from_bytes(data, "little")
            sock = (STATE / f"au-{s.st_ino}.sock").lstat()
            if (1000 <= rate <= 60000 and stat.S_ISSOCK(sock.st_mode)
                    and sock.st_uid == user and not sock.st_mode & 0o077):
                return s.st_ino, rate
    except OSError:
        pass
    return None


SIZES = ("2304x1440", "1920x1080", "1920x1200", "2560x1440", "3440x1440")
FEATURE = Path("/sys/module/video_rkisp/parameters/rm10_modes")


def configured_size():
    try:
        fields = (RUN / "video").read_text(encoding="ascii").split()
    except FileNotFoundError:
        return SIZES[0]
    if len(fields) != 8 or fields[-1] not in SIZES:
        raise ValueError("Invalid HDMI profile")
    return fields[-1]


def workers(size):
    if size == SIZES[0]:
        return DV
    if size == "3440x1440" or size not in SIZES or FEATURE.read_text().strip() != "1":
        raise ValueError("Kernel does not support the requested DVBM mode")
    return DV / size


def valid_timing(text, size="2304x1440"):
    if size not in SIZES:
        return False
    width, height = size.split("x")
    rate = r"(?:39\.9\d|40\.0[01])" if size == "3440x1440" else r"(?:59\.9\d|60\.0[01])"
    return (bool(re.search(rf"Active width:\s+{width}\b", text))
            and bool(re.search(rf"Active height:\s+{height}\b", text))
            and "progressive" in text
            and bool(re.search(rf"\({rate} frames per second\)", text)))


class TimingUnavailable(RuntimeError):
    """No qualified input yet. No route or MPP error is retryable here."""


class CaptureBusy(BlockingIOError):
    """A capture owner was observed before we changed the route."""


def timing_ok(timeout=2):
    try:
        text = sp.check_output(["v4l2-ctl", "-d", "/dev/kvmd-video-subdev", "--query-dv-timings"],
                               text=True, stderr=sp.DEVNULL, timeout=timeout)
    except (sp.CalledProcessError, sp.TimeoutExpired):
        return False
    return valid_timing(text, configured_size())


def idle_for_proof():
    check((CONFIG / "mode").read_text().strip() == "dvbm", "Mode changed")
    check(not (STATE / "hdmi.lease").exists(), "Viewer connected")


def wait_signal(deadline):
    # Wait outside the camera lock. A hotplug can publish one good timing
    # between two bad ones. Require consecutive samples before taking CIF.
    consecutive = polls = 0
    while time.monotonic() < deadline:
        idle_for_proof()
        left = deadline - time.monotonic()
        if left <= 0:
            break
        consecutive = consecutive + 1 if timing_ok(min(2, left)) else 0
        polls += 1
        if consecutive >= 2 and time.monotonic() <= deadline:
            idle_for_proof()
            if polls > 2:
                print(f"HDMI stable after {polls} timing checks", flush=True)
            return
        time.sleep(min(.25 if consecutive else .5, max(0, deadline - time.monotonic())))
    raise TimingUnavailable("Need the selected progressive HDMI timing")


def preflight():
    check(os.uname().release == "6.12.69-rm10-slice1", "Wrong kernel")
    check(os.geteuid() == 0 and defaults(), "Busy controls")
    status = sp.run(["fuser", "/dev/video0"], capture_output=True, timeout=2).returncode
    check(status in (0, 1), "CIF ownership check failed")
    if not status:
        raise CaptureBusy("CIF busy")
    if Path("/proc/mpp_service/rkvenc0/sessions-info").read_text().strip():
        raise CaptureBusy("MPP busy")
    check(int(Path("/sys/class/thermal/thermal_zone0/temp").read_text()) < 76500, "Hot device")
    check(PACK.read_text().strip() == "N", "Unexpected pixel packing")
    check(stat.S_ISCHR(Path("/dev/rm10-dvbm").lstat().st_mode), "No hardware gate")
    if not timing_ok():
        raise TimingUnavailable("Need the selected progressive HDMI timing")
    return isp_lab.mainpath()


@contextmanager
def exclusive(*, idle=False):
    with (DV / "picture").open("rb") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise CaptureBusy("Capture lock busy") from error
        if idle:
            idle_for_proof()
        node = preflight()
        if idle:
            idle_for_proof()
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
    import ids_stats
    ids_stats.HEIGHT = int(configured_size().split("x")[1])
    isp_lab.ROOT = workers(configured_size())
    isp_lab.CHILD.update(cwd=isp_lab.ROOT)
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
    if configured_size() == "3440x1440":
        # The ISP can pass the proof but stall on the first live frames.
        issue("fullframe")
        return
    issue("checking")
    started = time.monotonic()
    for attempt in range(3):
        try:
            idle_for_proof()
            qualify_pair(started + 34)
            idle_for_proof()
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


def qualify_pair(deadline):
    # Leave headroom for reset within the unit's 40 s start timeout.
    wait_signal(min(time.monotonic() + 12, deadline - 6))
    with exclusive(idle=True):
        size = configured_size()
        workers(size)
        results = []
        for variant in (68, 27):
            idle_for_proof()
            remaining = deadline - time.monotonic()
            check(remaining > 0, "Proof budget exhausted")
            path = RUN / f"proof-{variant}"
            with path.open("wb") as output:
                sp.run([sys.executable, "-I", "-B", __file__, str(variant)],
                       stdout=output, check=True, timeout=min(15, remaining))
            results.append(path)
        check(size == configured_size() and timing_ok(), "HDMI changed during proof")
        import ids_stats
        ids_stats.HEIGHT = int(size.split("x")[1])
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
        with sp.Popen([workers(configured_size()) / "picture", "23", "0", "direct"], env=env, pass_fds=descriptors,
                      stdin=sp.DEVNULL, stdout=output, **CHILD) as worker:
            try:
                while worker.poll() is None:
                    if lease() != key:
                        worker.terminate()
                        try:
                            worker.wait(timeout=4)
                        except sp.TimeoutExpired:
                            worker.kill()
                            worker.wait(timeout=2)
                        break
                    if trace and output.tell() > 12 * 1024 * 1024:
                        raise RuntimeError("Diagnostic trace limit")
                    time.sleep(0.15)
                if worker.returncode == 75:
                    return "late"
                if worker.returncode == 76:
                    return "unarmed"
                check(lease() != key or worker.returncode == 0, "ISP stopped before disconnect")
            finally:
                if worker.poll() is None:
                    worker.kill()
                    worker.wait(timeout=2)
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
                # Web capture uses a shared lock, independent of the lease.
                # Do not spend the one deferred proof while it still owns CIF.
                # exclusive(idle=True) checks both again before changing WIRE.
                with (DV / "picture").open("rb") as lock:
                    try:
                        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    except BlockingIOError:
                        pass
                    else:
                        return True
        time.sleep(1)
    return False


RECOVERY_COOLDOWN = 600.0


def monitor():
    # A restart can precede the release of the previous full-frame capture.
    # A rejected proof or an arbitrary worker fault must stay disarmed.
    reason = RUN / "issue"
    if not READY.exists() and reason.exists() and (CONFIG / "mode").read_text().strip() == "dvbm":
        initial = reason.read_text().strip()
        if initial == "timing":
            wait_signal(time.monotonic() + 90)
            idle_for_proof()
            qualify()
        elif initial == "busy" and wait_idle():
            qualify()
    last_recovery = None
    while READY.is_file():
        key = lease()
        if key:
            try:
                result = serve(key)
            except CaptureBusy as error:
                # A viewer arrived after qualification but KVMD already
                # owns the camera. Release the marker so demand.py can
                # request the existing stream instead of polling forever.
                print(error, flush=True)
                result = "busy"
            except BlockingIOError:
                time.sleep(0.2)
                continue
            if result in ("late", "unarmed", "busy"):
                READY.unlink(missing_ok=True)
                issue("stream" if result == "unarmed" else result)
                print(f"DVBM {result}, using completed frames", flush=True)
                now = time.monotonic()
                if last_recovery is not None and now - last_recovery < RECOVERY_COOLDOWN:
                    return
                if not wait_idle():
                    return
                last_recovery = time.monotonic()
                qualify()
        else:
            time.sleep(0.05)


def reset():
    READY.unlink(missing_ok=True)
    # Also executed by systemd after a forced stop of the entire ISP cgroup.
    # Only undo a route we set. Never change the route while web capture owns it.
    if OWNER.exists():
        with (DV / "picture").open("rb") as lock:
            deadline = time.monotonic() + 5.0
            while True:
                try:
                    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                    break
                except BlockingIOError:
                    if time.monotonic() >= deadline:
                        raise
                    time.sleep(0.05)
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
            issue("busy" if isinstance(error, CaptureBusy)
                  else "timing" if isinstance(error, TimingUnavailable)
                  else "proof" if cmd == "qualify" else "stream")
            print("Completed-frame fallback:", error, flush=True)
    elif cmd == "reset":
        reset()
    else:
        raise SystemExit(2)


if __name__ == "__main__":
    main(sys.argv[1])
