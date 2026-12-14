#!/usr/bin/env python3
"""Run on Rackside over SSH. Stdout is a binary capture, diagnostics go to stderr."""
import argparse
import collections
import contextlib
import hashlib
import http.client
import json
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import threading
import time


H264 = "kvmd::ustreamer::h264"
RAW = "kvmd::compare::raw"
SHM = Path("/dev/shm")
OVERRIDE = Path("/etc/kvmd/override.d/97-nv12-compare.yaml")
CONFIG = f"""kvmd:
    streamer:
        forever: true
        cmd_append:
            - "--raw-sink={RAW}"
            - "--raw-sink-mode=0600"
            - "--raw-sink-rm"
"""


def log(*args):
    print(*args, file=sys.stderr, flush=True)


def service(action):
    subprocess.run(["systemctl", action, "kvmd.service"], stdout=sys.stderr,
                   check=True, timeout=28)


def check_device():
    if "ID=rackside" not in Path("/etc/os-release").read_text().splitlines():
        raise RuntimeError("Expected Rackside OS")
    if b"rockchip,rv1126b" not in Path("/proc/device-tree/compatible").read_bytes().split(b"\0"):
        raise RuntimeError("Expected an RV1126B board")
    if os.geteuid() != 0:
        raise RuntimeError("Temporary kvmd override requires root")
    service("is-active")
    if os.path.lexists(OVERRIDE) or os.path.lexists(SHM / RAW):
        raise RuntimeError("Test override or sink exists. Inspect it before proceeding.")
    for path in [*OVERRIDE.parent.glob("*.yaml"), Path("/etc/kvmd/override.yaml")]:
        if any("cmd_append:" in line or "--raw-sink" in line for line in path.read_text().splitlines()
               if not line.lstrip().startswith("#")):
            raise RuntimeError(f"Custom streamer flags in {path}, refusing to override")
    options = subprocess.check_output(["ustreamer", "--help"], stderr=subprocess.STDOUT)
    if not all(opt in options for opt in (b"--raw-sink ", b"--raw-sink-mode", b"--raw-sink-rm")):
        raise RuntimeError("uStreamer lacks raw sink support")


@contextlib.contextmanager
def temporary_sink():
    # A dropped SSH connection must not leave an extra raw stream running.
    check_device()
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    fd = os.open(OVERRIDE, os.O_CREAT | os.O_WRONLY | os.O_EXCL, 0o644)
    inode = os.fstat(fd).st_ino
    started = False
    try:
        with os.fdopen(fd, "w") as out:
            os.fchmod(out.fileno(), 0o644)
            out.write(CONFIG)
        log("Starting kvmd with a private, temporary raw sink")
        started = True
        service("restart")
        until = time.monotonic() + 12
        while not all((SHM / name).exists() for name in (RAW, H264)):
            if time.monotonic() > until:
                raise RuntimeError("Timed out waiting for uStreamer sinks")
            time.sleep(.1)
        # The running kvmd has loaded the override. Don't keep it for the next start.
        if OVERRIDE.stat().st_ino != inode:
            raise RuntimeError("Override was replaced")
        OVERRIDE.unlink()
        yield RAW
    finally:
        if OVERRIDE.exists():
            if OVERRIDE.stat().st_ino != inode:
                raise RuntimeError("Override was replaced")
            OVERRIDE.unlink()
        if started:
            log("Restoring the ordinary kvmd service")
            service("restart")
            time.sleep(.7)
            service("is-active")
            if (SHM / RAW).exists():
                raise RuntimeError("Unexpected leftover raw sink after restart")


def stamp(frame):
    return tuple(frame[key] for key in ("width", "height", "grab_begin_ts", "grab_end_ts"))


def valid(frame, fourcc, since):
    return (frame and frame["online"] and frame["format"] == int.from_bytes(fourcc, "little")
            and frame["data"] and frame["grab_begin_ts"] > 0 and frame["grab_end_ts"] > since)


def capture(memsink, raw_name, count, require_sha=None, *, match_all=False):
    if match_all and not 1 <= count <= 16:
        raise ValueError("At most 16 matched reference frames")
    # Keep just a few frames in memory while MPP catches up. Never use nearest-time matching.
    recent = collections.deque()
    stop = threading.Event()
    errors = []
    constant_stamps = set()
    start = time.monotonic()

    def read_raw():
        try:
            reference = None
            with memsink(raw_name, wait_timeout=.15) as reader:
                while not stop.is_set():
                    frame = reader.wait_frame()
                    if valid(frame, b"NV12", start):
                        if require_sha:
                            if reference is None and hashlib.sha256(frame["data"]).hexdigest() == require_sha:
                                reference = frame["data"]
                            if frame["data"] == reference:
                                constant_stamps.add(stamp(frame))
                        recent.append(frame)
                        limit = max(2, min(8, (36 << 20) // len(frame["data"])))
                        while len(recent) > limit:
                            recent.popleft()
        except Exception as exc:
            errors.append(exc)

    thread = threading.Thread(target=read_raw, daemon=True)
    thread.start()
    packets = []
    samples = {}
    next_request = start + .45
    byte_count = 0
    try:
        with memsink(H264, wait_timeout=.15) as reader:
            while time.monotonic() < start + 10:
                if errors:
                    raise errors[0]
                request = not packets and time.monotonic() >= next_request
                packet = reader.wait_frame(key_required=request)
                if request:
                    next_request = time.monotonic() + 1
                if not valid(packet, b"H264", start + .4):
                    continue
                if not packets and not packet["key"]:
                    continue
                if packets and (packet["grab_end_ts"] <= packets[-1]["grab_end_ts"]
                                or stamp(packet)[:2] != stamp(packets[0])[:2]):
                    packets.clear()
                    samples.clear()
                    continue
                index = len(packets)
                byte_count = (byte_count if index else 0) + len(packet["data"])
                if byte_count > 32 << 20:
                    raise RuntimeError("Encoded sample exceeded the 32 MiB budget")
                packets.append(packet)
                if match_all and index == 0 and count * packet["width"] * packet["height"] * 3 // 2 > 64 << 20:
                    raise RuntimeError("Matched capture exceeds the RAM budget")
                if match_all or index in (0, count-1):
                    deadline = time.monotonic() + .010
                    while True:
                        match = next((raw for raw in tuple(recent) if stamp(raw) == stamp(packet)), None)
                        if match is not None:
                            samples[index] = match
                            break
                        if time.monotonic() >= deadline:
                            break
                        time.sleep(.001)
                    if match is None:
                        samples.clear()
                        packets.clear()
                        continue
                if len(packets) == count:
                    if require_sha and any(stamp(p) not in constant_stamps for p in packets):
                        raise RuntimeError("Cannot verify unchanged source for every packet. No frames exported.")
                    return packets, samples
        raise RuntimeError("No exact pair. Check HDMI signal and uStreamer output.")
    finally:
        stop.set()
        thread.join(timeout=2)


def meta(frame):
    return dict({k: v for k, v in frame.items() if k != "data"}, size=len(frame["data"]))


def video_state():
    try:
        with contextlib.closing(http.client.HTTPConnection("localhost", timeout=2)) as conn:
            conn.sock = socket.socket(socket.AF_UNIX)
            conn.sock.settimeout(2)
            conn.sock.connect("/run/kvmd/ustreamer.sock")
            conn.request("GET", "/state")
            state = json.loads(conn.getresponse().read(65536))["result"]
            return {key: state[key] for key in ("h264", "source")}
    except (OSError, ValueError, KeyError, http.client.HTTPException):
        return {}


def emit(packets, samples, output, state=None):
    header = {"version": 1, "state": state or {}, "packets": [meta(p) for p in packets],
              "samples": [dict(meta(f), index=i) for i, f in samples.items()]}
    output.write(json.dumps(header, allow_nan=False).encode() + b"\n")
    for frame in [*packets, *samples.values()]:
        output.write(frame["data"])


def main():
    import ustreamer
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--temporary-raw", action="store_true", help="restart kvmd twice")
    group.add_argument("--existing-raw", metavar="NAME", help="use an existing raw sink, no restart")
    group.add_argument("--check", action="store_true", help="check prerequisites only")
    parser.add_argument("--frames", type=int, default=16, choices=range(1, 181), metavar="1..180")
    parser.add_argument("--require-sha256", help="export only if every packet matches this NV12 source")
    args = parser.parse_args()
    if args.check:
        check_device()
        log("Temporary comparison supported")
        return
    if sys.stdout.isatty():
        parser.error("Redirect stdout to a private file on the client")
    if args.existing_raw and ("/" in args.existing_raw or not args.existing_raw.endswith(":raw")):
        parser.error("Expected a shared memory name ending in :raw")
    manager = temporary_sink() if args.temporary_raw else contextlib.nullcontext(args.existing_raw)
    with manager as raw:
        packets, samples = capture(ustreamer.Memsink, raw, args.frames, args.require_sha256)
        state = video_state()
        log("Streamer", state)
    log("Matched frames", list(samples), "of", len(packets))
    emit(packets, samples, sys.stdout.buffer, state)


if __name__ == "__main__":
    main()
