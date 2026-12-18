"""Read only hardware counters. No V4L2 pixels are mapped or sent."""
import os
from pathlib import Path
import select
import stat
import subprocess as sp
import sys
import time

from line_lab import check, idle

ROOT = Path("/run/rm10-line")
CHILD = dict(user="kvmd", group="kvmd", extra_groups=["video"], cwd=ROOT, env={})


def mainpath():
    nodes = [p.parent.name for p in Path("/sys/class/video4linux").glob("video*/name")
             if p.read_text().strip() == "rkisp_mainpath"]
    check(len(nodes) == 1, "Need exactly one ISP mainpath")
    node = "/dev/" + nodes[0]
    check(sp.run(["fuser", node], capture_output=True).returncode == 1, "Busy ISP")
    return node


def counters():
    items = list(Path("/sys/module").glob("*/parameters/rm10_start"))
    check(len(items) == 1, "No ISP diagnostic counters")
    def get(name):
        return int((items[0].parent / ("rm10_" + name)).read_text())

    # Both counters change in the same MP IRQ, but sysfs reads are separate.
    for _ in range(8):
        end = get("end")
        snap = [get("start"), end, get("y_match"), get("route")]
        if end == get("end"):
            return snap
    raise RuntimeError("Unstable ISP counter snapshot")


def delta(prev):
    now = counters()
    diff = [x - y for x, y in zip(now[:3], prev)]
    print("source", *diff, hex(now[3]), flush=True)
    check(min(diff) >= 3 and abs(diff[0] - diff[1]) <= 2,
          "Missing ISP start or mainpath IRQ")
    check(diff[2] == diff[1], "ISP writing a different buffer")
    check(now[3] & 32 and not now[3] & 2, "ISP2ENC offline or in readback")
    return now


def probe(variant, phase=0, lead=0):
    path = 5 if variant == -1 else 1
    with open("/dev/rm10-dvbm", "rb", buffering=0) as gate:
        fd = gate.fileno()
        args = [ROOT / "synth", str(fd), str(path), str(max(0, variant)), "0"]
        if phase:
            args.append(str(phase))
            if lead is not None:
                args.append(str(lead))
        r = sp.run(args,
                   pass_fds=(fd,), stdin=sp.DEVNULL, stdout=sp.PIPE,
                   timeout=7, text=True, **CHILD)
    print(r.stdout, end="", flush=True)
    r.check_returncode()
    proof = next(x for x in r.stdout.splitlines() if x.startswith("proof "))
    v = list(map(int, proof.split()[1:]))
    check(len(v) == 16 and v[0] == path and v[1] == max(0, variant)
          and v[2] == 1 and (phase or v[-1] == 1) and v[4] & 1 and not v[5] and v[12] > 3,
          "Invalid VEPU reference or no hardware samples")


def id_sweep(prev):
    # Keep every invalid attempt in the log. Limit each capture so it
    # cannot outlive the ISP source watchdog even if a job fails.
    start = int(os.environ.get("RM10_ID_START", 4))
    count = int(os.environ.get("RM10_ID_COUNT", 1))
    check(4 <= start <= 68 and 1 <= count <= 16 and start + count <= 69,
          "Invalid physical ID range")
    check(all(v == 68 or 24 <= v <= 27 or 4 <= v <= 7 or 20 <= v <= 23
              for v in range(start, start+count)), "Unsupported channel or source address")
    check(Path("/sys/module/video_rkcif/parameters/rm10_wire").read_text().strip() == "2",
          "Expected the physical byte route")
    for variant in range(start, start + count):
        from ids_stats import phases
        for target in phases():
            print("test", variant, target, flush=True)
            probe(variant, target, None)
        prev = delta(prev)


def run(mode, *, check_idle=idle):
    check(os.geteuid() == 0, "Need root to pass an isolated gate fd")
    check_idle()
    for item in (ROOT, ROOT / "synth", ROOT / "isp-source"):
        st = item.lstat()
        check(st.st_uid == 0 and not st.st_mode & 0o022, "Insecure lab file")
        check(stat.S_ISDIR(st.st_mode) if item == ROOT else stat.S_ISREG(st.st_mode),
              "Unexpected file type")
    node = mainpath()
    if mode == "idle":
        for v in (-1, 0, 1):
            probe(v)
        return
    with sp.Popen([ROOT / "isp-source", node], stdin=sp.PIPE,
                  stdout=sp.PIPE, **CHILD) as p:
        try:
            check(select.select([p.stdout], [], [], 6)[0]
                  and p.stdout.readline() == b"ready\n", "ISP stream did not start")
            time.sleep(0.3)
            prev = counters()
            time.sleep(0.25)
            prev = delta(prev)
            if mode == "ids":
                return id_sweep(prev)
            groups = {"source": (), "monitor": (-1, 0, 1), "request": (2, 3),
                      "marker": (-1, 0, 1, 2, 3), "wrapid": (2, 3)}
            for v in groups[mode]:
                if mode == "wrapid":
                    probe(v, 608, 1)
                elif mode == "marker":
                    lead = int(os.environ.get("RM10_PHASE_US", 12800))
                    check(lead == 0 or 12500 <= lead <= 15500, "Invalid marker timing")
                    for phase in (64, 608, 640, 608, 640):
                        probe(v, phase, lead)
                else:
                    for _ in range(5):
                        probe(v)
                time.sleep(0.15)
                prev = delta(prev)
        finally:
            p.stdin.close()
            check(p.wait(timeout=6) == 0, "ISP producer failed")


if __name__ == "__main__":
    check(len(sys.argv) == 2 and sys.argv[1] in ("idle", "source", "monitor", "request", "marker", "wrapid", "ids"),
          "Choose idle, source, monitor, request, marker, wrapid or ids")
    run(sys.argv[1])
