# SPDX-License-Identifier: GPL-3.0-or-later
"""Offscreen Moonlight test of a paired, video-only GL-RM10 lab server."""
import argparse
from collections import defaultdict
import json
import os
from pathlib import Path
import re
import resource
import select
import subprocess
import tempfile
import threading

import numpy as np

PRESENTATION = {"reserve": 0, "sync": 1, "timed": 2, "sync-timed": 3,
                "sync-short": 5}


def summarize(lines, duration):
    records = defaultdict(dict)
    for line in lines:
        match = re.fullmatch(r"RM10 ([RDGPBWMuqYol]) (\d+) (\d+) (\d+)", line.strip())
        if match:
            key, number, micros, event = match.groups()
            records[key][int(number)] = (int(micros), int(event))
    received = records["R"]
    order = sorted(received)
    if not order:
        raise ValueError("no received frames")
    start = received[order[0]][0]
    times = [received[i][0] for i in order]
    steady = [i for i in order if received[i][0] >= start + 1_000_000]
    if len(steady) < 2 or times[-1] <= start:
        raise ValueError("incomplete measurement")
    tags = records["W"]
    # A v3 mask may arrive before its detail picture is ready. Count a
    # composite only when the presentation event for this frame confirms it.
    presented_v3 = {
        i for i in order if i in tags and tags[i][1] > 0 and records["P"].get(i, (0, 0))[1]
    }
    # W is the incoming v3 tile count, B is coverage at Metal completion,
    # P is a presentation with detail. Never promote missing B events.
    covered = records["B"]
    confirmed = {
        i for i in presented_v3 if i in covered and
        covered[i][1] == tags[i][1] and tags[i][1] <= 1020
    }
    complete = {i for i in confirmed if covered[i][1] == 1020}
    gaps = [b - a - 1 for a, b in zip(order, order[1:])]
    out = {
        "requested_seconds": duration,
        "elapsed_seconds": round((times[-1]-start)/1e6, 4),
        "received": len(order),
        "decoded": len(records["D"]),
        "gpu": len(records["G"]),
        "shown": len(records["P"]),
        "shown_with_detail": sum(bool(v) for _, v in records["P"].values()),
        "missing_sequence_numbers": sum(gaps),
        "steady_missing": steady[-1]-steady[0]+1-len(steady),
        "v3_parsed": len(tags),
        "v3_full": sum(n == 1020 for _, n in tags.values()),
        "presented_with_v3": len(presented_v3),
        "presented_full": sum(tags[i][1] == 1020 for i in presented_v3),
        "confirmed_v3": len(confirmed),
        "confirmed_full": len(complete),
        "confirmed_partial": len(confirmed - complete),
        "coverage_missing": sum(i not in covered for i in presented_v3),
        "coverage_mismatch": sum(i in covered and i not in confirmed for i in presented_v3),
        "steady_received": len(steady),
        "steady_v3": sum(i in tags for i in steady),
        "steady_fps": round(1e6*(len(steady)-1)/(times[-1]-received[steady[0]][0]), 4),
        "wire_mbps": round(8*sum(v for _, v in received.values())/(times[-1]-start), 3),
        "first_v3_ms": round((min(t for t, _ in tags.values())-start)/1000, 3) if tags else None,
    }
    def percentiles_us(values):
        return [round(float(v)/1000, 3) for v in np.percentile(values, [50, 95, 99, 100])] if values else []

    # u is stamped at recvmsg return and emitted only after authentication.
    # UINT32_MAX marks an unavailable socket timestamp, never zero latency.
    shown_times = sorted(t for t, _ in records["P"].values())
    # Use presentation timestamps even if feedback arrived out of order.
    # Do not exclude missing IDs: those gaps are visible too.
    intervals = [b-a for a, b in zip(shown_times, shown_times[1:])]
    out["present_interval_ms"] = percentiles_us(intervals)
    out["present_over_50_ms"] = sum(dt>50000 for dt in intervals) if intervals else None
    out["present_over_40_ms"] = sum(dt>40000 for dt in intervals) if intervals else None
    out["hd_presentation"] = records["o"].get(0, (0, 0))[1]
    out["deadline_frames"] = len(records["l"])
    out["deadline_lead_ms"] = percentiles_us([v for _,v in records["l"].values()])
    ingress = {i: t-delay for i, (t, delay) in records["u"].items()
               if delay != 0xffffffff and t >= delay}
    out["kernel_timestamps"] = len(ingress)
    for kind, name in [("u", "socket_wait"), ("Y", "assembly"), ("q", "decoder_queue")]:
        out[name+"_ms"] = percentiles_us([
            records[kind][i][1] for i in order if i in records[kind]
            and (kind != "u" or i in ingress)
        ])
    for name, series in [("kernel", ingress),
                         ("reader", {i: t for i, (t, _) in records["u"].items()}),
                         ("submit", {i: t for i, (t, _) in received.items()})]:
        intervals = [series[i]-series[i-1] for i in order if i in series and i-1 in series]
        out[name+"_interval_ms"] = percentiles_us(intervals)
        out[name+"_over_50_ms"] = sum(dt > 50000 for dt in intervals) if intervals else None
    out["ingress_to_decode_ms"] = percentiles_us([
        records["D"][i][0]-ingress[i] for i in order if i in ingress and i in records["D"]
        and records["D"][i][0] >= ingress[i]
    ])
    for event, label in [("D", "decode"), ("G", "gpu"), ("P", "show")]:
        elapsed = [
            (records[event][i][0]-received[i][0])/1000
            for i in steady if i in records[event] and records[event][i][0] >= received[i][0]
        ]
        out["receive_to_"+label+"_ms"] = [
            round(float(value), 3) for value in np.percentile(elapsed, [50, 95, 99, 100])
        ] if elapsed else []
    out["windows"] = []
    for sec in range(0, duration, 60):
        frames = [i for i in order if sec <= (received[i][0]-start)/1e6 < sec+60]
        if not frames:
            continue
        out["windows"].append({
            "start_s": sec,
            "received": len(frames),
            "decoded": sum(i in records["D"] for i in frames),
            "parsed": sum(i in tags for i in frames),
            "shown": sum(i in records["P"] for i in frames),
            "enhanced": sum(bool(records["P"].get(i, (0, 0))[1]) for i in frames),
            "presented_with_v3": sum(i in presented_v3 for i in frames),
            "confirmed_v3": sum(i in confirmed for i in frames),
            "confirmed_full": sum(i in complete for i in frames),
            "missing": frames[-1]-frames[0]+1-len(frames),
        })
    return out


def measure(app, helper, seconds, presentation="reserve"):
    mode = PRESENTATION[presentation]
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory(prefix="prizma-rgb-") as tmp:
        ctrl, trace = (Path(tmp)/x for x in ("session", "counts"))
        for path in [ctrl, trace]:
            os.mkfifo(path, mode=0o600)
        sink = os.open(trace, os.O_RDWR | os.O_NONBLOCK)
        done = threading.Event()
        data = bytearray()

        def drain():
            while True:
                if select.select([sink], [], [], 0.1)[0]:
                    data.extend(os.read(sink, 65536))
                elif done.is_set():
                    return

        worker = threading.Thread(target=drain, daemon=True)
        worker.start()
        session = None
        try:
            client = subprocess.Popen([
                "/usr/bin/open", "-n", "-g", "-W", "--stdin", str(ctrl),
                "--stdout", str(trace), "--stderr", "/dev/null",
                "--env", "RM10_INDICATOR=1", str(app.resolve()), "--args", "--rm10-measure",
            ])
            # Do not launch a lease until the local consumer is ready.
            for _ in range(300):
                try:
                    fd = os.open(ctrl, os.O_WRONLY | os.O_NONBLOCK)
                    break
                except OSError as e:
                    import errno
                    if e.errno != errno.ENXIO or client.poll() is not None:
                        raise
                    done.wait(0.05)
            else:
                raise RuntimeError("client startup timed out")
            with os.fdopen(fd, "wb", buffering=0) as stream:
                os.set_blocking(fd, True)
                session = subprocess.Popen(
                    [str(helper.resolve()), str(seconds), "60", "auto"],
                    stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                )
                if not select.select([session.stdout], [], [], 25)[0]:
                    raise RuntimeError("session timeout")
                payload = session.stdout.readline(4096)
                if not payload.startswith(b"{") or not payload.endswith(b"\n"):
                    raise RuntimeError("no paired session")
                request = json.loads(payload)
                if request.get("audio") or request.get("fps") != 60 or request.get("mbps") != 150:
                    raise RuntimeError("unexpected stream parameters")
                request.update(pacing=11 if mode==3 else 9, drawables=2, toggle=False, hdPresentation=mode)
                stream.write(json.dumps(request, separators=(",", ":")).encode())
            if client.wait(timeout=seconds+50):
                raise RuntimeError("client error")
        finally:
            if session:
                try:
                    session.communicate(input=b"C", timeout=12)
                except subprocess.TimeoutExpired:
                    session.terminate()
                    session.wait(timeout=6)
            done.set()
            worker.join(2)
            os.close(sink)
    result = summarize(data.decode("ascii", errors="ignore").splitlines(), seconds)
    if result["hd_presentation"] != mode or (mode >= 2 and not result["deadline_frames"]):
        raise RuntimeError("requested Metal timing was not observed")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("launcher", type=Path)
    parser.add_argument("--seconds", type=int, choices=range(10, 701), default=600, metavar="10..700")
    parser.add_argument("--presentation", choices=PRESENTATION, default="reserve")
    args = parser.parse_args()
    print(json.dumps(measure(args.app, args.launcher, args.seconds, args.presentation), indent=2))
