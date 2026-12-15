"""Analyze frame IDs with server time stamps. Keep HDMI and encoded replay separate."""
import json
from pathlib import Path
import sys
from live_score import group,describe,offset,numbers

def replay(root,names,clocks):
    frames={k:[] for k in 'RDG'}
    results={}
    good=partial=blocks=0
    for name in names:
        sf={}
        for line in (root/(name+'.rows')).read_text().splitlines():
            if line.startswith('s '):
                idx,stamp,size,req=map(int,line.split()[1:])
                assert stamp not in sf
                sf[stamp]=idx,size,req
        # Discard one warmup loop and take four *complete* loops.
        source={k:v for k,v in sf.items() if 180<v[0]<=900}
        assert len(source)==720 and sum(r[1] for r in source.values())==4*9375000
        ids={}; failed=0
        for n,sof,_,_,errors in numbers(root/(name+'.socket'),5):
            if sof not in source: continue
            assert n not in ids
            ids[n]=sof
            failed+=errors
        assert len(set(ids.values()))==len(ids)
        count={k:0 for k in frames}
        seen=set()
        for line in (root/'build'/(name+'-0-live.metal')).read_text().splitlines():
            k,*fields=line.split()
            if k not in (*frames,'B'):continue
            n,t,val=map(int,fields)
            if n not in ids or (k,n) in seen:continue
            seen.add((k,n))
            if k=='B':
                assert 0<=val<=1620
                if 20<=(source[ids[n]][0]-1)%180<120:
                    blocks+=val
                    good+=1
                    partial+=int(0<val<1620)
                continue
            assert clocks[0][0]<t<clocks[-1][0]
            dt=t+offset(clocks,t)-ids[n]
            assert dt>0
            frames[k].append(dt)
            count[k]+=1
        results[name]=dict(sent=len(ids),failed_udp=failed,count=count,
            requests=sum(r[2] for r in source.values()))
    return dict(trials=results,mbps=25,submitted=720*len(names),
        metal_fps=len(frames['G'])/(12*len(names)),
        latency_ms_p50_p95_max={k:describe(v) for k,v in frames.items()},
        mixed_frames=good,partial_frames=partial,block_coverage=blocks/(good*1620) if good else None)

def report(path):
    clocks=[json.loads(row) for row in (path/'clock.txt').read_text().splitlines()]
    assert sorted(clocks)==clocks
    d={'base':group(path,['ctrla23','ctrlb23']), 'grid':group(path,['grida23','gridb23'])}
    for label,prefix in [('equal_base','raw'),('equal_grid','mix')]:
        names=[prefix+k+'23' for k in 'ab' if (path/(prefix+k+'23.socket')).exists()]
        if names:d[label]=replay(path,names,clocks)
    return d
if __name__=='__main__':
    print(json.dumps(report(Path(sys.argv[1])),indent=2))
