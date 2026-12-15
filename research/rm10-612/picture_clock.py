"""Calibrate CLOCK_MONOTONIC between the measuring Mac and one 6.12 lab boot."""

import argparse
import json
from pathlib import Path
import statistics
import subprocess
import time

REMOTE = """python3 -I -B -u -c 'import os,sys,time
if os.uname().release != "6.12.69-rm10-slice1": raise SystemExit(1)
print(1)
for line in sys.stdin: print(time.monotonic_ns()//1000)'"""


def clock():
    return time.clock_gettime_ns(time.CLOCK_MONOTONIC) // 1000


def sample(proc):
    batch = []
    for _ in range(24):
        start = clock()
        proc.stdin.write(b"t\n")
        proc.stdin.flush()
        remote = int(proc.stdout.readline())
        end = clock()
        mid = (start + end) / 2
        batch.append([end - start, remote - mid, mid])
    sub = sorted(batch)[:5]
    return [statistics.median(x[k] for x in sub) for k in (2, 1)] + [sub[0][0]]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host")
    parser.add_argument("--known-hosts", required=True)
    parser.add_argument("--identity", required=True)
    args = parser.parse_args()
    cmd = [
        "ssh",
        "-T",
        "-oBatchMode=yes",
        "-oStrictHostKeyChecking=yes",
        "-oForwardAgent=no",
        "-oClearAllForwardings=yes",
        "-oIdentitiesOnly=yes",
        "-oConnectTimeout=4",
        "-oServerAliveInterval=4",
        "-oServerAliveCountMax=2",
        "-oUserKnownHostsFile=" + args.known_hosts,
        "-i",
        args.identity,
        "root@" + args.host,
        REMOTE,
    ]
    with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        if proc.stdout.readline() != b"1\n":
            raise RuntimeError("Expected 6.12 test boot")
        for _ in range(125):
            print(json.dumps(sample(proc)), flush=True)
            if Path("stop-clock").exists():
                break
            time.sleep(3)
