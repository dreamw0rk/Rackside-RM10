# SPDX-License-Identifier: GPL-3.0-or-later
"""Replay decisions using only previously delivered Metal presentation feedback."""
from pathlib import Path
from collections import defaultdict
from statistics import median
import sys
import subprocess

def replay(exe, inputs):
    out=defaultdict(list)
    for path in inputs:
        rows=defaultdict(dict)
        for x in path.read_text().splitlines():
            k,i,t,v=x.split()
            rows[k][int(i)]=(int(t),int(v))
        events=sorted((t,k,i) for k in ('Q','p') for i,(t,_) in rows[k].items())
        stream=''.join(f"{k} {i} {t} {rows['P'].get(i,(0,))[0] if k=='p' else 0}\n" for t,k,i in events)
        result=subprocess.run([exe],input=stream,text=True,capture_output=True,check=True)
        for line in result.stdout.splitlines():
            i,f,c,z=map(int,line.split())
            if not rows['I'][i][1] or i not in rows['P']: continue
            actual=rows['P'][i][0]
            now=rows['Q'][i][0]
            if c:
                assert now<c<f and c-now<=(2200 if z else 650)
            out[path.parent.name,path.stem.split('-')[-1]].append((abs(actual-f) if f else None,c,z))
    for group,rows in sorted(out.items()):
        errors=[e for e,_,_ in rows if e is not None]
        calls=[e for e,c,z in rows if c]
        print(*group,'drawn',len(rows),'forecasts',len(errors),'calls',len(calls),
              'early attempts',sum(z for e,c,z in rows),'median error (us)',median(errors) if errors else '-',
              'manual median error (us)',median(calls) if calls else '-')

if __name__=='__main__':
    replay(sys.argv[1],list(map(Path,sys.argv[2:])))
