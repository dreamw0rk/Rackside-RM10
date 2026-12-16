# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a disposable diagnostic. Exercise actual timed calls even with a sleeping display.
Apply only relative call offsets from a prior feedback replay. No fabricated
presentedTime, panel rate or visibility data. Do not use this as a display test.
"""
import subprocess as sp
import json, os, sys, tempfile
from pathlib import Path
from collections import defaultdict
src=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(src/'offline' if (src/'offline/benchmark.py').is_file() else src))
from benchmark import check, dist, digest

def offsets(history,engine,frames):
    events=[]
    shown={}
    submitted={}
    for line in history.read_text().splitlines():
        k,i,t,v=line.split()
        i,t,v=int(i),int(t),int(v)
        if k=='Q': submitted[i]=t
        if k=='P': shown[i]=t
        if k in ('Q','p'): events.append((t,k,i))
    stream=''.join(f'{k} {i} {t} {shown.get(i,0) if k=="p" else 0}\n' for t,k,i in sorted(events))
    raw=sp.run([engine],input=stream,text=True,capture_output=True,check=True)
    delays=[0]*(frames+133)
    for line in raw.stdout.splitlines():
        i,f,c,z=map(int,line.split())
        if c and i<len(delays):
            delays[i]=c-submitted[i]
            check(100<delays[i]<=(2200 if z else 650),'deadline out of range')
    return delays

def build(work,bundle,waits):
    root=work/'src/rackside-native'
    root.mkdir(parents=True)
    (work/'research').symlink_to((src/'../../research').resolve())
    (root/'offline').mkdir()
    for x in [*src.glob('*.h'),src/'Video.metal',*(src/'offline').glob('*')]:
        if x.is_file(): (root/x.relative_to(src)).symlink_to(x)
    video=(src/'Video.m').read_text()
    marker='timing=rnPlanPresent(&prediction->history,rnHostUS());'
    check(video.count(marker)==1,'unknown renderer')
    block='static const unsigned delay[]={'+','.join(map(str,waits))+'};'
    block+='timing.now=rnHostUS(); if(n<sizeof(delay)/sizeof(*delay) && delay[n]) timing.call=timing.now+delay[n];'
    (root/'Video.m').write_text(video.replace(marker,block))
    out=work/'bin'
    out.mkdir()
    (out/'scene.rnb').symlink_to(bundle/'Contents/Resources/scene.rnb')
    sp.run(['bash','offline/build.sh'],cwd=root,env=dict(os.environ,BENCH_OUT=str(out)),check=True)
    return out/'Rackside Bench.app/Contents/MacOS/RacksideBench'

def analyze(folder):
    sums={}
    for trace in sorted(folder.glob('*.rows')):
        r=defaultdict(dict)
        plan=json.loads(trace.with_suffix('.json').read_text())
        for line in trace.read_text().splitlines():
            k,i,t,v=line.split()
            r[k][int(i)]=int(t)
        ids=range(121,481)
        manual=[i for i in ids if plan['waits'][i]]
        check(manual and all(i in r['G'] for i in ids),'GPU completions missing')
        check(manual==[i for i in ids if i in r['y']],'present call count')
        check(not any(r[k] for k in 'blux'),'unexpected probe')
        check(all(r['t'][i]-r['j'][i]==plan['waits'][i] for i in manual),'offset drift')
        sums[trace.stem]=dict(frames=len(ids),calls=len(manual),visible=sum(i in r['v'] for i in ids),
            requested_ms=dist([plan['waits'][i] for i in manual]),
            call_slip_ms=dist([r['y'][i]-r['t'][i] for i in manual]),
            hevc_to_gpu_ms=dist([r['G'][i]-r['R'][i] for i in ids]))
    return sums

if __name__=='__main__':
    folder=Path(sys.argv[1]).resolve()
    if len(sys.argv)>2:
        folder.mkdir()
        bundle,engine=Path(sys.argv[2]).resolve(),Path(sys.argv[3]).resolve()
        for name in sys.argv[4:]:
            history=Path(name)
            _,timing,policy=history.stem.split('-')
            waits=offsets(history,engine,360)
            with tempfile.TemporaryDirectory() as tmp:
                exe=build(Path(tmp),bundle,waits)
                (folder/(history.stem+'.json')).write_text(json.dumps(dict(waits=waits,
                    source_sha256=digest(history),binary=digest(exe)),indent=2))
                raw=sp.check_output([exe,'predict','360',timing,'small','0'],timeout=20)
                (folder/history.name).write_bytes(raw)
    print(json.dumps(analyze(folder),indent=2))
