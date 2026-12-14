#!/usr/bin/env python3
"""Run a temporary sender over authenticated SSH. No server or persistent installation."""
import argparse
from pathlib import Path
import os
import shlex
import struct
import subprocess
import sys

import scenes

HERE = Path(__file__).resolve().parent
# The SSH connection carries seven modules, then one reference if replaying.
# Replay drops root before creating files and cannot restart a service.
LOADER = """
import os, pwd, sys, tempfile, struct, runpy
from pathlib import Path
if 'ID=rackside' not in Path('/etc/os-release').read_text().splitlines():
    raise SystemExit('Expected Rackside')
if '--live' not in sys.argv or '--existing-raw' in sys.argv:
    user = pwd.getpwnam('kvmd')
    os.initgroups(user.pw_name,user.pw_gid)
    os.setgid(user.pw_gid)
    os.setuid(user.pw_uid)
with tempfile.TemporaryDirectory(prefix='rm10-video-',dir='/tmp') as tmp:
    for name in ('nvt.py','video.py','scenes.py','board.py','capture.py','tiles.so','venc.so'):
        n, = struct.unpack('!I',sys.stdin.buffer.read(4))
        if not 0 < n <= 4*1024*1024:
            raise SystemExit('Bad module size')
        data = sys.stdin.buffer.read(n)
        if len(data) != n:
            raise SystemExit('Incomplete module')
        (Path(tmp)/name).write_bytes(data)
    sys.path.insert(0,tmp)
    runpy.run_path(tmp+'/board.py',run_name='__main__')
"""


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("host")
    p.add_argument("codec", choices=("nvt", "264", "265", "match"))
    p.add_argument("--build", type=Path, default=HERE/"build")
    p.add_argument("--known-hosts")
    p.add_argument("--identity")
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument("--replay", type=Path, help="one local packed 1080p NV12 frame")
    mode.add_argument("--live", action="store_true", help="temporary raw sink, restarts kvmd TWICE")
    mode.add_argument("--existing-raw", help="read an existing sink without restarting services")
    p.add_argument("--seconds", type=int, default=15)
    p.add_argument("--tile", type=int, choices=[16,32,64], default=32)
    p.add_argument("--kbps", type=int, default=20000)
    p.add_argument("--gop", type=int, default=0)
    p.add_argument("--odd", action="store_true", help="separate 9 px scrolling stress replay")
    p.add_argument("--limit", type=int, help="short replay for smoke tests")
    a = p.parse_args()
    if a.codec == "match" and a.replay:
        p.error("Matched mode requires a live sink")
    if sys.stdout.isatty():
        p.error("Use a pipe or a private file for binary stdout")
    ssh = ["ssh", "-T", "-oBatchMode=yes", "-oStrictHostKeyChecking=yes", "-oCompression=no",
           "-oClearAllForwardings=yes", "-oForwardAgent=no", "-oConnectTimeout=6"]
    if a.known_hosts:
        ssh += ["-oUserKnownHostsFile="+a.known_hosts]
    if a.identity:
        ssh += ["-oIdentitiesOnly=yes", "-i", a.identity]
    opts = [a.codec,"--tile",str(a.tile),"--kbps",str(a.kbps),"--gop",str(a.gop)]
    if a.odd:
        if not a.replay:
            p.error("--odd requires --replay")
        opts.append("--odd")
    if a.limit:
        opts.extend(["--limit",str(a.limit)])
    if not a.replay:
        opts.extend(["--live","--seconds",str(a.seconds)])
        if a.existing_raw:
            opts.extend(["--existing-raw",a.existing_raw])
    blob = bytearray()
    for path in [HERE/"nvt.py", HERE/"video.py", HERE/"scenes.py", HERE/"board.py", HERE.parent/"capture.py",
                 a.build/"tiles.so", a.build/"venc.so"]:
        data = path.read_bytes()
        blob.extend(struct.pack("!I",len(data)))
        blob.extend(data)
    if a.replay:
        if a.replay.stat().st_size != scenes.SIZE:
            p.error("Expected one packed 1080p NV12 frame")
        blob.extend(a.replay.read_bytes())
    cmd = [*ssh, "--", "root@"+a.host, shlex.join(["python3","-I","-B","-c",LOADER,*opts])]
    return subprocess.run(cmd, input=blob).returncode


if __name__ == "__main__":
    sys.exit(main())
