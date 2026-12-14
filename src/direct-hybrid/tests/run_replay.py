"""Host launcher. Upload an ephemeral replay to a trusted Rackside board over SSH."""
import argparse
from pathlib import Path
import shlex
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
LOADER = """
import os, pwd, sys, tempfile, struct, runpy
from pathlib import Path
if 'ID=rackside' not in Path('/etc/os-release').read_text().splitlines():
    raise SystemExit('Expected Rackside')
user=pwd.getpwnam('kvmd')
os.initgroups(user.pw_name,user.pw_gid)
os.setgid(user.pw_gid)
os.setuid(user.pw_uid)
with tempfile.TemporaryDirectory(prefix='hybrid-check-',dir='/tmp') as tmp:
    (Path(tmp)/"codec").mkdir()
    for name in ("codec/hybrid.py","codec/pipeline.so","codec/nvt.py","codec/tiles.so","scenes.py","replay.py"):
        n, = struct.unpack("<I",sys.stdin.buffer.read(4))
        if not 0<n<4<<20: raise ValueError("Bad module size")
        data=sys.stdin.buffer.read(n)
        if len(data)!=n: raise EOFError("Missing module")
        (Path(tmp)/name).write_bytes(data)
    sys.path.insert(0,tmp)
    runpy.run_path(tmp+"/replay.py",run_name="__main__")
"""


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("host")
    p.add_argument("base", type=Path)
    p.add_argument("--paced",action="store_true",help="60 Hz synthetic benchmark, JSONL timing data only")
    p.add_argument("--qhd", action="store_true", help="Tile the test frame to 2560x1440")
    p.add_argument("--dma", action="store_true", help="Use Linux DMA heap buffers")
    p.add_argument("--build", type=Path, default=HERE.parent/"build")
    p.add_argument("--known-hosts", required=True)
    p.add_argument("--identity", required=True)
    args = p.parse_args()
    if (sys.stdout.isatty() and not args.paced) or args.base.stat().st_size != 3110400:
        p.error("Use a 1080p source and pipe stdout to a private file")
    bundle = bytearray()
    files = [HERE/"native.py", args.build/"native/pipeline.so", args.build/"native/nvt.py", args.build/"native/tiles.so"]
    for path in [*files, HERE.parents[2]/"research/nv12/stream/scenes.py", HERE/("paced.py" if args.paced else "replay.py")]:
        data = path.read_bytes()
        bundle.extend(struct.pack("<I",len(data)) + data)
    bundle.extend(args.base.read_bytes())
    cmd = ["ssh","-T","-oBatchMode=yes","-oStrictHostKeyChecking=yes","-oForwardAgent=no",
           "-oClearAllForwardings=yes","-oIdentitiesOnly=yes","-oConnectTimeout=6",
           "-oUserKnownHostsFile="+args.known_hosts,"-i",args.identity,"--","root@"+args.host,
           shlex.join(["python3","-I","-B","-c",LOADER] + (["--dma"] if args.dma else []) + (["--qhd"] if args.qhd else []))]
    subprocess.run(cmd,input=bundle,check=True)


if __name__ == "__main__":
    main()
