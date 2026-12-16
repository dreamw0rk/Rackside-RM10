"""Identical paced HEVC replay. Only artificial frames, no host or credentials."""
from concurrent.futures import ThreadPoolExecutor
import argparse
import json
import os
from pathlib import Path
import re
import statistics
import struct
import subprocess as sp
import sys
import threading
import time

here = Path(__file__).resolve().parent
sys.path[:0] = [str(here), str(here.parent)]
from bench import sample, percentiles
from grid import grid, unit


def encoded():
    stream = sp.check_output([
        "ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
        "testsrc2=s=1536x1088:r=60,pad=2304:1440:384:160:color=0x324155,drawgrid=w=128:h=64:t=1:c=white@0.2",
        "-frames:v", "180", "-c:v", "hevc_videotoolbox", "-realtime", "1", "-bf", "0",
        "-g", "180", "-b:v", "15M", "-bsf:v", "hevc_metadata=aud=insert", "-f", "hevc", "pipe:1"])
    pictures = []
    ps = {}
    for nal in re.split(b"\0\0\0?\1",stream):
        if not nal:
            continue
        kind = nal[0] >> 1
        if kind == 35:
            pictures.append(bytearray())
        elif kind in (32, 33, 34):
            ps[kind] = b"\0\0\0\1"+nal
        elif kind < 32:
            pictures[-1] += b"\0\0\0\1"+nal
    assert len(pictures) == 180 and len(ps) == 3
    aux = unit(480, "silver")
    mask = b"\xff"*202+b"\x0f"
    frames = []
    for j, data in enumerate(pictures):
        key = 16 <= (data[4]>>1) <= 23
        extra = grid(mask,aux if key or j<4 else b"")
        parts = [(3,ps[32]),(1,ps[33]),(2,ps[34])] if key else []
        parts.append((0,data+extra))
        # Include Moonlight-style trailing zero padding at varying boundaries.
        padding = (-(sum(len(v) for _,v in parts)+8))%1152
        parts[-1] = (0,parts[-1][1]+bytes(padding))
        frames.append((int(key),len(parts),sum(len(v) for _,v in parts),
                       b"".join(struct.pack("<II", k, len(v))+v for k,v in parts)))
    return frames


def trial(exe, mode, frames, indicator=True):
    env = dict(os.environ, RM10_INDICATOR=str(int(indicator)), RM10_SYNC=str(int(mode=="sync")),
               RM10_CPU=str(int(mode=="cpu")))
    env.pop("RM10_COMPUTE",None)
    if mode=="compute":
        env["RM10_COMPUTE"]="1"
    records, stop = [], threading.Event()
    with ThreadPoolExecutor(2) as pool, sp.Popen([exe,"--rm10-pipe"],env=env,stdin=sp.PIPE,stdout=sp.PIPE) as app:
        trace = pool.submit(app.stdout.read)
        pool.submit(sample,app.pid,stop,records)
        try:
            app.stdin.write(struct.pack("<III",0x524d3130,8,0))
            for i,(key,count,size,body) in enumerate(frames*2):
                if i == 1:
                    start = time.monotonic()+.4
                if i:
                    time.sleep(max(0,start+(i-1)/60-time.monotonic()))
                app.stdin.write(struct.pack("<5I",i+1,key,i*1000//60,count,size)+body)
                app.stdin.flush()
            app.stdin.close()
            assert app.wait(timeout=8) == 0
        finally:
            stop.set()
    events = trace.result().decode().splitlines()
    rows = {k:{} for k in "VRMDQGPB"}
    for line in events:
        if re.fullmatch(r"RM10 [VRMDQGPB] [0-9]+ [0-9]+ [0-9]+",line):
            _,k,n,t,x = line.split()
            rows[k][int(n)] = (int(t),int(x))
    ids = set(range(61,301))
    assert ids <= rows["R"].keys() and ids <= rows["D"].keys()
    assert all(rows["D"][i][1]&2 for i in ids)
    if mode!="old":
        assert rows["V"][0][1] == {"cpu":2,"compute":3,"gpu":11,"sync":15}[mode] - (0 if indicator else 2)
        assert all(rows["M"][i][1]&3 == 3 for i in ids)
    rs = [s for s in records if rows["R"][61][0] <= s[0] <= rows["R"][301][0]]
    a,b=rs[0],rs[-1]
    assert len(rs)>25
    result = {"mode":mode,"cpu":round(100*(b[1]-a[1])/(b[0]-a[0]),2),
              "MiB":round(statistics.median(s[3] for s in rs)/2**20,1),
              "rate":round(sum(rows["R"][i][1]*8 for i in ids)/4e6,2)}
    for phase in "DGP":
        values = [(rows[phase][i][0]-rows["R"][i][0])/1000 for i in ids.intersection(rows[phase])]
        result[phase] = percentiles(values)
        result[phase+"_count"]=len(values)
    result["coverage"]=round(sum(rows["B"].get(i,[0,0])[1] for i in ids)/1620/len(ids)*100,3)
    return result,events


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe")
    parser.add_argument("directory",type=Path)
    parser.add_argument("--old")
    parser.add_argument("--masked", action="store_true", help="Same masked window for 0.1 vs 0.2, no readout of display latency")
    args=parser.parse_args()
    args.directory.mkdir(parents=True,exist_ok=False)
    frames = encoded()
    result=[]
    modes=(["old"] if args.old else [])+["cpu","compute","gpu","sync"]
    if args.masked:
        if not args.old:
            parser.error("--masked requires --old")
        modes=["old","gpu"]
    for i,mode in enumerate(modes+modes[::-1]):
        out,events=trial(args.old if mode=="old" else args.exe,mode,frames,not args.masked)
        print(out,flush=True)
        result.append(out)
        (args.directory/f"{i}-{mode}.rows").write_text("\n".join(events)+"\n")
        (args.directory/"comparison.json").write_text(json.dumps(result,indent=2)+"\n")
