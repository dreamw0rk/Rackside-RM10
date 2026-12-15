"""Paired unprivileged synthetic MPP benchmark, via an authenticated SSH pipe.

Only uses an already idle, manually staged RM10. Does not stop services or
change device settings. Output crops contain synthetic data exclusively.
"""

import argparse
import ctypes as ct
import json
import signal
import statistics
import struct
import subprocess
import time
from pathlib import Path

HEADER = struct.Struct("<9Q")
PINGS = 24
CROP = 2 * 296 * 780
MAX = 2304 * 1440 * 2


def now():
    return time.clock_gettime_ns(time.CLOCK_MONOTONIC) // 1000


def exact(pipe, size):
    buf = pipe.read(size)
    if len(buf) != size:
        raise EOFError(f"short record {len(buf)}/{size}")
    return buf


def sync(p):
    samples = []
    for _ in range(PINGS):
        a = now()
        p.stdin.write(b"p")
        p.stdin.flush()
        (remote,) = struct.unpack("<Q", exact(p.stdout, 8))
        b = now()
        samples.append((b - a, (a + b) / 2 - remote, remote))
    near = sorted(samples)[:5]
    return [statistics.median(col) for col in zip(*near)]


def check_header(data, i, mode):
    idx, ready, start, packed, mdone, adone, done, m, a = HEADER.unpack(data)
    if (
        idx != i
        or not 0 < ready <= start <= packed <= mdone <= done
        or not 6 <= m <= MAX
        or not (packed <= adone <= done and 6 <= a <= MAX if mode else adone == a == 0)
    ):
        raise ValueError(f"invalid pair at {i}")
    return [idx, ready, start, packed, mdone, adone, done, m, a]


def run(args):
    if any(Path(args.label + ext).exists() for ext in (".json", ".raw")):
        raise FileExistsError("choose a fresh label")
    live = int(not args.burst)
    # Mode and count are argparse-restricted integers. All paths on the device
    # are fixed and the root-owned staging directory is read-only to kvmd.
    binary = "ring" if args.ring else "sender"
    remote = f"""set -eu
cd /run/rm10-422
exec 9</usr/libexec/rm10/hevc/dvbm/picture
flock -n -x 9
test ! -e /run/rm10-moonlight/state/hdmi.lease
test -z "$(cat /proc/mpp_service/rkvenc0/sessions-info)"
test "$(cat /sys/module/video_rkcif/parameters/rm10_wire)" = 0
test "$(cat /sys/class/thermal/thermal_zone0/temp)" -lt 76000
exec timeout 26 setpriv --no-new-privs python3 -I -B -c 'import os,sys,pwd,grp
uid, gid = pwd.getpwnam("kvmd")[2:4]
os.setgroups([grp.getgrnam("video").gr_gid])
os.setgid(gid)
os.setuid(uid)
os.execv(sys.argv[1],sys.argv[1:])' \
  ./{binary} {args.mode} {args.frames} {live}"""
    ssh = [
        "ssh",
        "-T",
        "-oBatchMode=yes",
        "-oIdentitiesOnly=yes",
        "-oStrictHostKeyChecking=yes",
        "-oClearAllForwardings=yes",
        "-oForwardAgent=no",
        "-oConnectTimeout=4",
        "-oServerAliveInterval=3",
        "-oServerAliveCountMax=2",
        "-oUserKnownHostsFile=" + str(args.known_hosts.resolve()),
        "-i",
        str(args.identity.resolve()),
        "root@" + args.host,
        remote,
    ]
    rows = []
    images = bytearray()
    if live:
        dec = ct.CDLL("./receiver.dylib")
        dec.receive.argtypes = [
            ct.c_char_p,
            ct.c_int,
            ct.c_char_p,
            ct.c_int,
            ct.POINTER(ct.c_uint64),
        ]
        dec.crop.argtypes = [ct.c_int, ct.c_int, ct.c_void_p, ct.c_size_t]
        t = (ct.c_uint64 * 4)()
        out = ct.create_string_buffer(CROP)
    with subprocess.Popen(ssh, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
        try:
            if exact(p.stdout, 4) != b"D422":
                raise ValueError("wrong magic")
            first = sync(p)
            for i in range(args.frames):
                r = check_header(exact(p.stdout, HEADER.size), i, args.mode)
                if live:
                    m, a = r[-2:]
                    main, detail = exact(p.stdout, m), exact(p.stdout, a)
                    rc = dec.receive(main, m, detail, a, t)
                    if rc or not 0 <= now() - t[3] < 1000000:
                        raise ValueError(f"frame {i} hardware decode error {rc}")
                    r.extend(t)
                    if not args.ring and i >= 60 and i % 3 == 0:
                        n = min(i % 180, 119)
                        if dec.crop(
                            488 + 10 * min(n, 120 - n), bool(args.mode), out, CROP
                        ):
                            raise ValueError("bad crop")
                        images.extend(out.raw)
                rows.append(r)
            last = sync(p)
            p.stdin.close()
            if p.stdout.read(1) or p.wait(timeout=5):
                raise ValueError("unclean sender exit")
        finally:
            if p.poll() is None:
                p.terminate()
            if live:
                dec.reset()
    result = dict(
        mode=args.mode, stream=live, ring=args.ring, clocks=[first, last], rows=rows
    )
    if images:
        with open(args.label + ".raw", "xb") as f:
            f.write(images)
    with open(args.label + ".json", "x") as f:
        json.dump(result, f)
    if len(rows) > 61:
        print(
            args.label,
            "fps",
            round((len(rows) - 61) * 1e6 / (rows[-1][6] - rows[60][6]), 2),
            "p50 us",
            statistics.median(r[6] - r[2] for r in rows[60:]),
            "RTT",
            first[0],
            last[0],
            flush=True,
        )


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("host")
    ap.add_argument(
        "mode", type=int, choices=[0, 1, 2], help="0 main, 1 serial, 2 concurrent"
    )
    ap.add_argument("label")
    ap.add_argument("--identity", type=Path, required=True)
    ap.add_argument("--known-hosts", type=Path, required=True)
    ap.add_argument("--frames", type=int, default=420)
    ap.add_argument("--burst", action="store_true")
    ap.add_argument(
        "--ring", action="store_true", help="replay eight pre-filled DMA buffers"
    )
    opt = ap.parse_args()
    if not 1 <= opt.frames <= 720:
        ap.error("frame count out of bounds")
    signal.alarm(35)
    run(opt)
