"""Pool two equal windows per mode on the exact server SOF timeline."""
import argparse
from pathlib import Path
import json
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'dual422'/'enhanced'))
from metal_report import analyze, offset, describe, numbers

def group(root,names):
    trials={}
    frames={k:[] for k in 'RDG'}
    enhanced=0
    nbytes=0
    clocks=[json.loads(l) for l in (root/'clock.txt').read_text().splitlines()]
    for name in names:
        res=trials[name]=analyze(root,name,20)
        t={};sizes={}
        for line in (root/(name+'.rows')).read_text().splitlines():
            f=line.split()
            if f[0]=='t': t[int(f[1])]=int(f[2])//1000
            if f[0]=='u': sizes[int(f[1])]=int(f[5])
        lo=min(t.values())+2000000
        ids={n:sof for n,sof,*_ in numbers(root/(name+'.socket'),5) if lo<=sof<lo+20000000}
        sent=set(ids.values())
        nbytes+=sum(sizes[k] for k,v in t.items() if v in sent)
        observed={k:set() for k in frames}
        for line in (root/'build'/(name+'-0-live.metal')).read_text().splitlines():
            k,*fields=line.split()
            if k not in frames:continue
            n,stamp,val=map(int,fields)
            if n in ids and n not in observed[k]:
                observed[k].add(n)
                frames[k].append(stamp+offset(clocks,stamp)-ids[n])
                if k=='G':enhanced+=int(bool(val&1))
        for k in frames:
            if len(observed[k])!=res[k]['count']:raise ValueError((name,k))
    duration=20*len(names)
    return dict(trials=trials,summary=dict(
        fps={k:len(v)/duration for k,v in frames.items()},
        latency_ms_p50_p95_max={k:describe(v) for k,v in frames.items()},
        capture_gaps=sum(t['capture_gaps'] for t in trials.values()),
        failed_udp=sum(t['failed_udp'] for t in trials.values()),
        detail_pct=round(100*enhanced/len(frames['G']),3),
        encoder_mbps=round(nbytes*8/duration/1e6,4)))

if __name__=='__main__':
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('root',type=Path)
    root=ap.parse_args().root
    groups={'stock':['stockfirst23','stocklast23'],'guard':['ctrlfirst23','ctrlsecond23'],
            'npu':['npufirst23','npusecond23'],'cache':['cachedfirst23','cachedlast23']}
    print(json.dumps({k:group(root,v) for k,v in groups.items()},indent=2))
