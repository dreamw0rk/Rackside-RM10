"""Verify RM10 numeric local-gate traces, including synthetic submission gaps."""
import json
import sys
from pathlib import Path

def audit(root):
    out={}
    for test in ('blockguard','stress'):
        plans=(root/(test+'.plan')).read_text().splitlines()
        for index,plan in enumerate(plans):
            mode,delay,frames=map(int,plan.split())
            key=f'{test}-{index:02d}'
            records=(root/test/(key+'.txt')).read_text().splitlines()
            if mode!=4 or len(records)!=frames:raise ValueError(key)
            last=0
            inj=gaps=estop=prefix=lost=wraps=0
            for i,line in enumerate(records):
                label,*row=line.split()
                num,planned,age,submit,m,seq,prev,fid,ln,slot,ctrl,err,irq,part,sof,start,end,ready,fe=map(int,row)
                valid=(label=='a' and i==num and planned==int(delay>0 and i%15==10)
                       and m in (69,70) and prev==last and seq>prev and 0<=fid<=255
                       and 1<=ln<=544 and 0<=slot<=3 and not err and irq&1
                       and sof<=start<fe and start<end<=ready
                       and (not part or (prev and seq==prev+1)))
                if not valid: raise ValueError((key,i))
                if planned:
                    if age<delay or m!=70 or part or seq<=prev+1:raise ValueError((key,i,'gap'))
                    inj+=1
                gaps+=int(bool(prev and seq>prev+1))
                if prev:
                    lost+=seq-prev-1
                    wraps+=int(fid<prior_id)
                prior_id=fid
                estop+=int(m==70)
                prefix+=part
                last=seq
            out[key]=dict(frames=frames,injected=inj,mode70=estop,gapped_jobs=gaps,
                          skipped_inputs=lost,wraps=wraps,early_parts=prefix,errors=0)
    return dict(trials=out,summary={k:sum(item[k] for item in out.values()) for k in next(iter(out.values()))})
if __name__=='__main__':
    print(json.dumps(audit(Path(sys.argv[1])),indent=2))
