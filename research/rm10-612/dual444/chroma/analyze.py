"""Compare fixed-length lab phases. No wall-clock synchronization or image data."""
import argparse, json, statistics as st
from pathlib import Path

def quant(a, p):
    return sorted(a)[int((len(a)-1)*p)]
def times(values):
    a=list(values)
    return [round(quant(a,p)/1000,3) for p in (.5,.95,.99)]
def summarize(prefix, pooled=False, continuous=False):
    rows=[]
    jobs=[]
    for line in prefix.with_suffix('.board').read_text().splitlines():
        if line.startswith('async14 '):
            jobs.append(list(map(int,line.split()[1:])))
        if line.startswith('c14 '):
            rows.extend([list(map(int,z.split(','))) for z in line.split()[1:]])
    assert rows and all(len(r) in (13,16) for r in rows)
    assert all(l[2]<r[2] and l[4]<r[4] for l,r in zip(rows,rows[1:]))
    submitted=[r for r in rows if r[1] in (4,5,6,7,8,9) and r[10]]
    assert len(submitted)==len(jobs)
    # A single detail job can run at a time. No results cross a phase reset.
    by_seq={}
    for r,j in zip(submitted,jobs):
        assert int(r[1]==5)==j[0]
        by_seq[r[2]]=j[1:]
    start=rows[0][4]
    client=[s.split() for s in prefix.with_suffix('.metal').read_text().splitlines()]
    rcv={int(n):int(t) for k,n,t,v in client if k=='R'}
    zero=min(rcv.values())
    cpu=[json.loads(s) for s in prefix.with_suffix('.cpu').read_text().splitlines()]
    report=[]
    groups={}
    phases=sorted({r[0] for r in rows})
    if continuous:
        assert phases==[0], 'continuous runs need exactly one mode'
        # Anchor both clocks independently on their first frame. Keep an
        # integral number of seconds, away from startup and teardown.
        span=int(min(rows[-1][4]-start, max(rcv.values())-zero)/1e6)-2
        assert span>=10
    else:
        span=10
    for i in phases:
        # Guard both boundaries. Each clock uses its own first frame as origin.
        lo=(12*i+1.5)*1e6
        hi=lo+span*1e6
        if rows[-1][4]-start<hi or max(rcv.values())-zero<hi:continue
        frames=[r for r in rows if lo<=r[4]-start<hi]
        assert all(r[0]==i and r[1]==frames[0][1] for r in frames)
        mode=['base','neon','shadow','npu','async_neon','async_npu','async_pump','async_solid','async_mapped','async_inline'][frames[0][1]]
        gpu=[(int(n),int(t),int(v)) for k,n,t,v in client if k=='G' and lo<=int(t)-zero<hi]
        payload=[int(v) for k,n,t,v in client if k=='R' and lo<=int(t)-zero<hi]
        usage=[d for d in cpu if lo+1e6<=d['at']*1e6-start<hi]
        assert len(usage)>=4 and len(gpu)>5
        groups.setdefault(mode,[]).append((i,frames,gpu,payload,usage))
    for mode,items in groups.items():
        for subset in ([items] if pooled else [[item] for item in items]):
            idx=[item[0] for item in subset]
            frames,gpu,payload,usage=([v for item in subset for v in item[k]] for k in range(1,5))
            dropped=sum(f[-1][2]-f[0][2]+1-len(f) for _,f,*_ in subset)
            intervals=[b[1]-a[1] for _,_,g,*_ in subset for a,b in zip(g,g[1:])]
            seconds=span*len(idx)
            rate=1/seconds
            if mode in ('base','shadow'):
                assert all(not r[11] and not r[7] for r in frames) and all(not v for _,_,v in gpu)
            if mode in ('npu','async_npu'):
                assert any(r[11] for r in frames) and any(v for _,_,v in gpu)
            report.append(dict(phase=idx if pooled else idx[0],mode=mode,seconds=seconds,frames=len(frames),fps=round(len(frames)*rate,2),
                dropped=dropped,gpu=len(gpu),gpu_fps=round(len(gpu)*rate,2),
                received=len(payload),over100=sum(r[5]-r[3]>100000 for r in frames),
                tiles_mean=round(st.mean(r[12] for r in frames),2),
                tagged=sum(v>0 for _,_,v in gpu),jobs=sum(r[10] for r in frames),
                bitrate=round(sum(payload)*8/(seconds*1e6),3),cpu=round(st.mean(a[0] for d in usage for a in d['cpu']),2),
                npu=round(st.mean(d['npu'] for d in usage),2),peak_C=max(d['temp'] for d in usage)/1000,
                enc_ms=times(r[6] for r in frames),pack_ms=times(r[7] for r in frames),
                wait_ms=times(r[8] for r in frames),late=sum(r[8]>0 for r in frames),
                pipeline_ms=times(r[5]-r[4] for r in frames),cif_ms=times(r[5]-r[3] for r in frames),
                over_budget=sum(r[5]-r[4]>16667 for r in frames),
                gpu_interval_ms=times(intervals),
                rx_gpu_ms=times(t-rcv[n] for n,t,_ in gpu if n in rcv)))
            report[-1]['cpu_cores']=[round(st.mean(x[0] for x in core),2) for core in zip(*(d['cpu'] for d in usage))]
            if continuous:
                report[-1]['full_processed']=len(rows)
                report[-1]['full_seq_skips']=rows[-1][2]-rows[0][2]+1-len(rows)
                report[-1]['full_input_fps']=round((rows[-1][2]-rows[0][2])*1e6/(rows[-1][3]-rows[0][3]),4)
                report[-1]['continuous_gpu_fps']=round((len(gpu)-1)*1e6/(gpu[-1][1]-gpu[0][1]),4)
                report[-1]['max_age_ms']=max(r[5]-r[3] for r in rows)/1000
                report[-1]['max_gpu_gap_ms']=max(intervals)/1000
                report[-1]['gpu_gaps_gt_25ms']=sum(v>25000 for v in intervals)
                report[-1]['gpu_gaps_gt_34ms']=sum(v>34000 for v in intervals)
                report[-1]['tag_ratio']=round(st.mean(v>0 for _,_,v in gpu),6)
                report[-1]['blocks_pct']=round(st.mean(r[12] for r in frames)/16.2,3)
            if mode.startswith('async'):
                events=[by_seq[r[2]] for r in frames if r[10]]
                for name,values in zip(['prepare_ms','rga_ms','run_ms','export_ms'],zip(*events)):
                    if name=='prepare_ms' or mode=='async_npu':
                        report[-1][name]=times(values)
            if mode=='npu':
                for name,k in [('rga_ms',13),('run_ms',14),('export_ms',15)]:
                    report[-1][name]=times(r[k] for r in frames if r[7])
    return sorted(report,key=lambda r:r['phase'])

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--continuous',action='store_true')
    parser.add_argument('trace',type=Path)
    args=parser.parse_args()
    print(json.dumps(dict(phases=summarize(args.trace,False,args.continuous),
                          pooled=summarize(args.trace,True,args.continuous)),indent=2))
