# SPDX-License-Identifier: GPL-3.0-or-later
"""Correlate raw host-time GPU, drawable and NSScreen events without assuming scanout."""
from bisect import bisect_left, bisect_right
from collections import Counter
from statistics import median

SLOW_US = 10000
ALIGN_US = 250
SLOT_US = 600
POLL_LIMIT_US = 6000
GUARD_US = 1000

def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def classify(g, p, polls, updates, minimum, maximum, step, tolerance=SLOT_US):
    """polls and updates are in observation order. Never sort framebuffer time."""
    left=bisect_left(polls, g-maximum-12000)
    right=bisect_right(polls, p+12000)
    changes=[]
    for j in range(left,right):
        if j==left or updates[j]!=updates[j-1]:
            changes.append((updates[j],j))
    status=dict(category='unmatched',edges=[],interior=0,match_us=None)
    if not changes:
        return status
    # Pick the nearest marker. Never invent or shift a framebuffer timestamp.
    end=min(range(len(changes)),key=lambda j:abs(changes[j][0]-p))
    delta=changes[end][0]-p
    status['match_us']=delta
    if abs(delta)>ALIGN_US:
        return status
    start=end
    while start>0 and changes[start][0]>g:
        start-=1
    first,idx=changes[start]
    if start==end or first<=0 or first>g:
        return status
    ts=[u for u,j in changes[start:end+1]]
    status['edges']=[u-g for u in ts]
    start_poll=max(0,bisect_right(polls,first)-1)
    stop=changes[end][1]
    if stop<=start_poll or any(polls[j]-polls[j-1]>POLL_LIMIT_US for j in range(start_poll+1,stop+1)):
        status['category']='poll_gap'
        return status
    if any(t<=0 or t>polls[j]+ALIGN_US for t,j in changes[start:end+1]):
        status['category']='irregular'
        return status
    intervals=[b-a for a,b in zip(ts,ts[1:])]
    def plausible(dt):
        if dt<minimum-tolerance or dt>maximum+tolerance: return False
        if not step: return True
        slot=round((dt-minimum)/step)
        return slot>=0 and abs(dt-minimum-slot*step)<=tolerance
    if not all(plausible(dt) for dt in intervals):
        status['category']='irregular'
        return status
    interior=sum(g+GUARD_US<=u<p-GUARD_US for u in ts[1:-1])
    status['interior']=interior
    if interior:
        status['category']='passing_fast' if all(abs(dt-minimum)<=tolerance for dt in intervals) else 'passing_mixed'
    elif len(intervals)==1 and intervals[0]>minimum+tolerance:
        status['category']='single_long'
    elif len(intervals)==1:
        status['category']='single_fast'
    else:
        status['category']='boundary'
    return status


def clock_samples(r,ids):
    meta={i:x for i,(t,x) in r['b'].items()}
    require(set(meta)==set(range(6)) and meta[5]==1 and not r['x'],'missing or changed screen')
    require(meta[1]>0 and meta[2]>=meta[1] and meta[4]>0,'bad screen intervals')
    require(set(r['c'])==set(r['o'])=={0,1},'missing clock calibration')
    reference=[r['o'][i][0]-r['c'][i][0] for i in (0,1)]
    drift=reference[1]-reference[0]
    require(abs(drift)<5000,'host clock discontinuity')
    require(set(r['l'])==set(r['u'])==set(range(1,len(r['u'])+1)),'incomplete screen sampling')
    polls=[r['l'][i][0] for i in range(1,len(r['u'])+1)]
    updates=[r['u'][i][0] for i in range(1,len(r['u'])+1)]
    require(polls and all(b>=a for a,b in zip(polls,polls[1:])),'out of order polls')
    require(polls[0]<r['g'][ids[0]][0] if ids[0] in r['g'] else polls[0]<r['R'][ids[0]][0]-reference[0],
            'probe started late')
    require(polls[-1]>max(r['v'][i][0] for i in ids if i in r['v']),'probe stopped early')
    return meta,drift,polls,updates


def correlate(r,ids,tolerance=SLOT_US):
    visible=[i for i in ids if i in r['P']]
    require(visible and set(visible)==set(ids).intersection(r['v']),'missing raw presentation')
    require(set(ids).intersection(r['G'])==set(ids).intersection(r['g']),'missing raw GPU completion')
    require(all(r['v'][a][0]<r['v'][b][0] for a,b in zip(visible,visible[1:])),'reversed host presents')
    sampled=bool(r['b'])
    if sampled:
        meta,drift,polls,updates=clock_samples(r,ids)
    frames=[]
    for i in visible:
        g,p=r['g'][i][0],r['v'][i][0]
        require(p>=g and abs((p-g)-(r['P'][i][0]-r['G'][i][0]))<250,'GPU and display clock mismatch')
        prev=r['v'].get(i-1)
        # A newer frame is already complete while the immediately preceding
        # drawable still has a future presentation time. This does not locate
        # the queue inside the OS or establish when a frame became eligible.
        ahead=prev[0]-g if prev else None
        stages=dict(n=i,wait=p-g,total=r['P'][i][0]-r['R'][i][0],
                    prior=ahead,acquire=r['a'][i][0]-r['A'][i][0])
        if sampled:
            stages.update(classify(g,p,polls,updates,meta[1],meta[2],meta[3],tolerance))
        frames.append(stages)
    result=dict(probe=sampled,**describe(frames))
    if sampled:
        lo=bisect_left(polls,r['g'][visible[0]][0])
        hi=bisect_right(polls,r['v'][visible[-1]][0])
        require(hi>lo+2,'insufficient polls')
        gaps=[polls[j]-polls[j-1] for j in range(lo+1,hi)]
        diffs=[updates[j]-updates[j-1] for j in range(lo+1,hi) if updates[j]!=updates[j-1]]
        result.update(request_hz=meta[0],min_us=meta[1],max_us=meta[2],step_us=meta[3],
                      target_poll_us=meta[4],polls=hi-lo,clock_drift_us=drift,
                      poll_gap_max_us=max(gaps),poll_gap_over_6ms=sum(t>POLL_LIMIT_US for t in gaps),
                      poll_gap_p50_us=median(gaps),read_p50_us=median(r['l'][j+1][1] for j in range(lo,hi)),
                      changes=len(diffs),reverse=sum(t<0 for t in diffs),
                      too_short=sum(0<t<meta[1]-tolerance for t in diffs))
    return result,frames


def describe(frames):
    def subset(part):
        def overlaps(f):
            return f['prior'] is not None and f['prior']>ALIGN_US
        return dict(count=len(part),overlap=sum(map(overlaps,part)),
                    matched=sum(f.get('match_us') is not None and abs(f['match_us'])<=ALIGN_US for f in part),
                    passing_or_overlap=sum(overlaps(f) or f.get('interior',0)>0 for f in part),
                    passing=sum(f.get('interior',0)>0 for f in part),
                    categories=dict(sorted(Counter(f.get('category','off') for f in part).items())))
    slow=[f for f in frames if f['wait']>SLOW_US]
    late=[f for f in frames if f['total']>16683]
    return dict(visible=subset(frames),slow=subset(slow),late=subset(late),
                above_frame=subset([f for f in frames if f['wait']>16683]))
