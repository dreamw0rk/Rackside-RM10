"""Run a reversible, version-checked RAM test on one RM10. No flash writes."""
import argparse
from pathlib import Path
import shlex
import struct
import subprocess

from device import overlay

HERE = Path(__file__).resolve().parent


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("host")
    p.add_argument("action", choices=("check", "apply", "remove"))
    p.add_argument("--known-hosts", required=True)
    p.add_argument("--identity", required=True)
    p.add_argument("--build", type=Path, default=HERE/"build")
    args = p.parse_args()
    payload = bytearray()
    if args.action == "apply":
        for name in (*overlay.NATIVE,*overlay.STATIC):
            data = (args.build/("native" if name in overlay.NATIVE else "web")/name).read_bytes()
            payload.extend(struct.pack("<I",len(data))+data)
    code = (HERE/"device/overlay.py").read_text()
    cmd = ["ssh","-T","-oBatchMode=yes","-oStrictHostKeyChecking=yes","-oForwardAgent=no",
           "-oClearAllForwardings=yes","-oIdentitiesOnly=yes","-oConnectTimeout=6",
           "-oUserKnownHostsFile="+args.known_hosts,"-i",args.identity,"--","root@"+args.host,
           shlex.join(["python3","-I","-B","-c",code,args.action])]
    raise SystemExit(subprocess.run(cmd,input=payload).returncode)


if __name__ == "__main__":
    main()
