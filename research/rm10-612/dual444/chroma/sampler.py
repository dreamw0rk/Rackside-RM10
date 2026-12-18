from pathlib import Path as P
import json,time,os
def snap():
    times={}
    for row in P('/proc/stat').read_text().splitlines()[1:5]:
        k,*rest=row.split()
        fields=list(map(int,rest[:8]))
        times[k]=(sum(fields),fields[3]+fields[4],fields[6])
    threads={}
    for name in ('sender','sender-wide','rm10-moonlight'):
        for comm in P('/proc').glob('[0-9]*/comm'):
            try:
                if comm.read_text().strip()!=name:continue
                for stat in comm.parent.glob('task/*/stat'):
                    line=stat.read_text()
                    f=line.split(') ')[-1].split()
                    threads[stat.parent.name]=(int(f[11])+int(f[12]),int(f[36]),name)
            except OSError:pass
    return (time.monotonic(),times,threads)
prev=None
for i in range(140):
    if not P('/run/rm10-moonlight/state/hdmi.lease').is_file():
        if prev:break
        time.sleep(.5);continue
    cur=snap()
    if prev:
        delta=cur[0]-prev[0]
        cpu=[]
        for k,(total,idle,softirq) in cur[1].items():
            a,b,c=prev[1][k]
            cpu.append([round(100-100*(idle-b)/max(total-a,1),1), round(100*(softirq-c)/max(total-a,1),1)])
        work=[[int(k),round(100*(v[0]-prev[2][k][0])/os.sysconf("SC_CLK_TCK")/delta,1),v[1],int(v[2]=="rm10-moonlight")] for k,v in cur[2].items() if k in prev[2] and v[0]>prev[2][k][0]]
        print(json.dumps(dict(at=cur[0],cpu=cpu,work=work,npu=int(P('/sys/kernel/debug/rknpu/load').read_text().split(':')[-1].strip(' %\n')),freq=int(P('/sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq').read_text()),temp=int(P('/sys/class/thermal/thermal_zone0/temp').read_text()))),flush=True)
    prev=cur;time.sleep(.92)
