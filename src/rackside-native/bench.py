#!/usr/bin/env python3
"""Numeric-only resource and timing comparison for the two RM10 measurement binaries."""
import argparse
import ctypes as ct
import json
from pathlib import Path
import runpy
import statistics as stats
import subprocess
import sys
import threading
import time

probe = Path(__file__).resolve().parents[1] / "moonlight/test/run.py"


def sample(pid, done, out):
    lib = ct.CDLL("/usr/lib/libproc.dylib")
    tb = (ct.c_uint32 * 2)()
    ct.CDLL(None).mach_timebase_info(tb)
    buf = (ct.c_uint64 * 32)()
    while not done.is_set():
        if lib.proc_pid_rusage(pid, 2, ct.byref(buf)):
            break
        # rusage_info_v2 starts with UUID (16 bytes). User and system are
        # Mach ticks on Apple Silicon. Do not treat these as nanoseconds.
        out.append([time.clock_gettime_ns(time.CLOCK_MONOTONIC) // 1000,
                    (buf[2] + buf[3]) * tb[0] / tb[1] / 1000, buf[8], buf[9]])
        done.wait(0.10)


def live(args):
    records = []
    done = threading.Event()
    original = subprocess.Popen
    worker = None

    class Monitor(original):
        def __init__(self, cmd, *a, **kw):
            nonlocal worker
            super().__init__(cmd, *a, **kw)
            if len(cmd) == 2 and cmd[1] in ("--rm10-measure", "--rm10-pipe"):
                worker = threading.Thread(target=sample, args=(self.pid, done, records))
                worker.start()

    name = args.label
    out = Path(name + ".resources")
    if out.exists():
        raise FileExistsError(out)
    subprocess.Popen = Monitor
    sys.argv = [str(probe), args.host, "live", "--mac", "2304", "--mbps", "60",
                "--seconds", str(args.seconds), "--label", name, "--enhanced", str(args.exe)]
    if args.pipe:
        sys.argv.append("--external-receiver")
    try:
        runpy.run_path(str(probe), run_name="__main__")
    finally:
        done.set()
        if worker:
            worker.join()
        subprocess.Popen = original
        out.write_text(json.dumps(records))


def percentiles(values):
    if not values:
        return None
    v = sorted(values)
    return [round(stats.median(v), 3), round(v[int(.95*(len(v)-1))], 3)]


def read(name, seconds=10):
    rows = {k: {} for k in "RBDQGPMVH"}
    for line in Path("build", name + "-0-live.metal").read_text().splitlines():
        k, i, t, x = line.split()
        if k in rows:
            rows[k].setdefault(int(i), (int(t), int(x)))
    # Fixed interval after 2 s warmup. Group by reception, never truncate
    # a frame because its completion crossed the window boundary.
    lo = min(t for t, _ in rows["R"].values()) + 2_000_000
    hi = lo + seconds * 1_000_000
    if max(t for t, _ in rows["R"].values()) < hi:
        raise ValueError(f"{name} ended before the {seconds}s window was complete")
    ids = {i for i, (t, _) in rows["R"].items() if lo <= t < hi}
    samples = [s for s in json.loads(Path(name + ".resources").read_text()) if lo <= s[0] < hi]
    if len(samples) < 60 or len(ids) < 50:
        raise ValueError("Short trace")
    start, end = samples[0], samples[-1]
    info = {"frames": len(ids), "samples": len(samples),
            "cpu": 100*(end[1]-start[1])/(end[0]-start[0]),
            "rss_mib": stats.median(s[2] for s in samples)/2**20,
            "footprint_mib": stats.median(s[3] for s in samples)/2**20,
            "au_mbps": sum(rows["R"][i][1] for i in ids)*8/(seconds*1e6)}
    for phase in "RDQGP":
        data = rows[phase]
        info[phase+"_fps"] = len(ids.intersection(data))/seconds if data else None
        if phase != "R":
            info["to_"+phase+"_ms"] = percentiles([(data[i][0]-rows["R"][i][0])/1000
                                                   for i in ids.intersection(data)])
    info["color_fps"] = sum(rows["G"][i][1] & 1 for i in ids.intersection(rows["G"]))/seconds
    info["tile_pct"] = 100*sum(rows["B"][i][1] for i in ids.intersection(rows["B"]))/(len(ids)*1620)
    ticks = sorted(t for t, _ in rows["H"].values() if lo <= t < hi)
    if len(ticks) > 1 and ticks[-1] > ticks[0]:
        info["display_callbacks_hz"] = (len(ticks)-1)*1e6/(ticks[-1]-ticks[0])
    if rows["M"]:
        path = rows["V"].get(0, (0, 0))[1]
        meta = [rows["M"][i][1] for i in ids if i in rows["M"]]
        info["metal"] = bool(path & 1)
        info["indicator"] = bool(path & 2)
        info["vsync"] = bool(path & 4)
        info["vertex"] = bool(path & 8)
        info["suffix_absent"] = sum((f & 1) == 0 for f in meta)
        info["suffix_unrecognized"] = sum((f & 11) == 9 for f in meta)
        info["generation"] = sum(bool(f & 2) for f in meta)
        info["in_place"] = sum(bool(f & 4) for f in meta)
        info["metadata_rows"] = len(meta)
    if rows["P"]:
        info["present_coverage"] = 100*len(ids.intersection(rows["P"]))/len(ids)
        if info["present_coverage"] < 95:
            info["P_fps"] = info["to_P_ms"] = None
    for k, v in info.items():
        if isinstance(v, float):
            info[k] = round(v, 3)
    return info


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest="mode", required=True)
    run = sub.add_parser("live")
    run.add_argument("host")
    run.add_argument("label")
    run.add_argument("exe", type=Path)
    run.add_argument("--pipe", action="store_true")
    run.add_argument("--seconds",type=int,default=15,metavar="8..90",choices=range(8,91))
    report = sub.add_parser("report")
    report.add_argument("names", nargs="+")
    report.add_argument("--seconds",type=int,default=10,metavar="1..87",choices=range(1,88))
    opts = p.parse_args()
    if opts.mode == "live":
        if not opts.label.isalnum() or not opts.exe.is_file():
            p.error("Bad label or executable")
        live(opts)
    else:
        print(json.dumps({name: read(name, opts.seconds) for name in opts.names}, indent=2))
