#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare Metal presentation policies using the same synthetic HEVC access units."""
import argparse
from collections import defaultdict
from datetime import datetime
import hashlib
import json
import math
import os
from pathlib import Path
from statistics import median
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
from screen import correlate

STAGES = dict(release='IR', decode='RD', drawable='AL', prepare='LQ',
              submit='QK', gpu='KG', ready='RG', wait='GP', display='RP')
PROBES = ('screen120', 'screen80', 'screen60')
POLICIES = PROBES + ('stock', 'tuned', 'sync', 'plain', 'triple', 'pool', 'fixed', 'adaptive', 'link', 'link_sync', 'surface', 'spare', 'reserve', 'predict')
CADENCES = ('steady', 'cachea23', 'basec23', 'burst', 'hold')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check(ok, why):
    if not ok:
        raise ValueError(why)


def dist(us):
    x = sorted(us)
    if not x:
        return None
    return [round(v/1000, 3) for v in
            (median(x), x[math.ceil(.95*len(x))-1], x[math.ceil(.99*len(x))-1], x[-1])]


class NonMonotonicPresentation(ValueError):
    """No valid frame rate can be assigned to this trial."""


def predictive_events(r, qids, details, stats):
    """Only raw host times are comparable to the predictions."""
    if not any(r[k] for k in 'jifty'):
        return
    check(not any(r[k] for k in 'blux'), 'unexpected screen sampling')
    check(all(set(r[k])==set(r['Q']) for k in 'jift'), 'missing presentation plan')
    check(set(r['y'])=={i for i,(t,_) in r['t'].items() if t}, 'missing or duplicate present call')
    previous=0
    for i in sorted(r['Q']):
        now,early=r['j'][i]
        prev,forecast,call=(r[k][i][0] for k in 'ift')
        check(now>0 and early in (0,1) and (not early or call), 'invalid plan')
        check(bool(prev)==bool(forecast), 'missing prior presentation')
        if forecast:
            check(previous and prev==r['v'].get(previous,(0,))[0] and prev<=now<forecast
                  and 7500<=forecast-prev<=21000, 'stale forecast')
        if call:
            actual=r['y'][i][0]
            check(now+100<call<forecast and call-now<=(2200 if early else 650),
                  'out-of-budget present')
            check(now<=actual and (i not in r['v'] or actual<=r['v'][i][0]), 'invalid present order')
            if early:
                check(call==prev+(forecast-prev)//2-5900,'incorrect half-period target')
        previous=i
    fc=[i for i in qids if r['f'][i][0]]
    calls=[i for i in fc if r['t'][i][0]]
    def error(i): return r['v'][i][0]-r['f'][i][0]
    stats['forecast_abs']=[abs(error(i)) for i in fc if i in r['v']]
    stats['selected_abs']=[abs(error(i)) for i in calls if i in r['v']]
    stats['present_delay']=[r['y'][i][0]-r['j'][i][0] for i in calls]
    stats['call_slip']=[r['y'][i][0]-r['t'][i][0] for i in calls]
    stats['call_to_visible']=[r['v'][i][0]-r['y'][i][0] for i in calls if i in r['v']]
    details.update(plans=len(qids),forecasts=len(fc),manual=len(calls),
                   earlier=sum(r['j'][i][1] for i in calls),
                   forecast_hits=sum(e<=1000 for e in stats['forecast_abs']),
                   call_hits=sum(e<=1000 for e in stats['selected_abs']),
                   late_call=sum(s>200 for s in stats['call_slip']),
                   manual_dropped=sum(i not in r['v'] for i in calls))


def read(path, count):
    r = defaultdict(dict)
    for line in path.read_text().splitlines():
        k, frame, time, value = line.split()
        i = int(frame)
        check(i not in r[k], f"duplicate {k} {i}")
        r[k][i] = (int(time), int(value))
    check(r['V'][0][1] & 11 == 9, 'Metal vertex path required')
    ids = sorted(i for i in r['I'] if r['I'][i][1])
    check(len(ids) == count and ids == list(range(121, 121 + count)), 'incomplete window')
    a, b = ids[0], ids[-1]+1
    check(b in r['I'] and all(i in r['R'] for i in range(a, b+1)), 'incomplete feed')
    period = r['I'][b][0]-r['I'][a][0]
    actual = r['R'][b][0]-r['R'][a][0]
    check(period > 0 and abs(actual-period) < 25000, 'source timing error')
    counts = {k:sum(i in r[k] for i in ids) for k in 'RDQKGP'}
    check(counts['D']==count and counts['K']==counts['G'], 'decoder or GPU timestamps missing')
    check(all(r['M'][i][1] == 15 for i in ids), 'Adaptive 4:2:2 metadata unavailable')
    check(all(i in r['L'] and r['L'][i][1] == (2304<<16 | 1440)
              for i in ids if i in r['G']), 'unexpected drawable size')
    check(all(i in r['G'] and r['P'][i][0]>=r['G'][i][0] for i in ids if i in r['P']),
          'presentation without GPU completion')
    check(counts['P'] or not r['z'], 'Metal did not show any frames. Check that the Mac is unlocked and the display is awake.')
    check(counts['P'] >= .95*count, 'too few visible frames to compare')
    check(all(r['B'][i][1] > 0 if r['G'][i][1] else r['B'][i][1] == 0
              for i in ids if i in r['G']), 'mismatched tile count')
    stats = {k:[r[y][i][0]-r[x][i][0] for i in ids if i in r[x] and i in r[y]]
             for k,(x,y) in STAGES.items()}
    tick = [t for t,v in r['H'].values() if r['R'][a][0]<=t<r['R'][b][0]]
    shown = [r['P'][i][0] for i in ids if i in r['P']]
    # Order matters: a delayed older presentation may never win over a newer one.
    stats['input_interval'] = [r['R'][i+1][0]-r['R'][i][0] for i in ids]
    stats['target_display'] = [r['P'][i][0]-r['I'][i][0] for i in ids if i in r['P']]
    stats['deviation'] = [abs(v-u-16683) for u,v in zip(shown,shown[1:])]
    active = r['Z'].get(0,(0,0))[1]
    decision_ids = [i for i in ids if i in r['J']]
    check(not active or set(decision_ids)==set(ids).intersection(r['Q']), 'missing decision')
    check(active or not decision_ids, 'unexpected pacing decisions')
    check(set(decision_ids) == set(ids).intersection(r['E']), 'missing jitter sample')
    flags = [r['J'][i][1] for i in decision_ids]
    check(all(r['R'][i][0] <= r['J'][i][0] <= r['E'][i][0] for i in decision_ids),
          'invalid timing sequence')
    stats['pacer_cost'] = [r['E'][i][0]-r['J'][i][0] for i in decision_ids]
    stats['estimated_jitter'] = [r['E'][i][1] for i in decision_ids]

    stats['interval'] = [v-u for u,v in zip(shown,shown[1:])]
    if any(t<=0 for t in stats['interval']):
        visible=[i for i in ids if i in r['P']]
        invalid=[(i,j,r['P'][j][0]-r['P'][i][0]) for i,j in zip(visible,visible[1:])
                 if r['P'][j][0]<=r['P'][i][0]]
        raise NonMonotonicPresentation(f'repeated or reversed presentedTime (frames, delta us) {invalid}')
    # A link update provides both a submission deadline and a separate
    # estimated presentation time. Keep them distinct from actual display.
    latency = r['Y'].get(0,(0,0))[1]
    sync = bool(r['O'][0][1]&128)
    check(sync == bool(r['V'][0][1]&4), 'inconsistent display sync')
    qids = [i for i in ids if i in r['Q']]
    submitted = qids if latency else []
    for key in 'TNS':
        check(set(ids).intersection(r[key])==set(submitted), 'missing or unexpected link timing')
    check(all(r['A'][i][1] in r['H'] and
              r['H'][r['A'][i][1]][0] <= r['A'][i][0] <= r['Q'][i][0] <= r['S'][i][0]
              and r['T'][i][0] <= r['N'][i][0] for i in submitted), 'invalid link timing')
    callbacks = [r['A'][i][1] for i in submitted]
    check(all(a<b for a,b in zip(callbacks,callbacks[1:])), 'duplicate or reordered update')
    check(not set(r['z']).intersection(r['P']), 'invalid visibility marker')
    stats['decode_to_draw'] = [r['L'][i][0]-r['D'][i][0] for i in qids]
    stats['deadline_margin'] = [r['T'][i][0]-r['S'][i][0] for i in submitted]
    stats['prediction_error'] = [r['P'][i][0]-r['N'][i][0] for i in submitted if i in r['P']]
    stats['callback_to_target'] = [r['N'][i][0]-r['H'][r['A'][i][1]][0] for i in submitted]
    tiles = [r['B'][i][1] for i in ids if i in r['G']]
    check(tiles and sum(tiles)>0 and all(0<=n<=1620 for n in tiles), 'no valid detail layer')
    payload = [r['R'][i][1] for i in ids]
    details = dict(us=period, frames=count, written=counts['P'], completions=counts['G'],
                   dropped=count-counts['P'], cpu_us=r['C'][0][1], ticks=len(tick),
                   bytes=sum(payload), tiles=sum(tiles), eligible=sum(i in r['U'] for i in ids),
                   mapped_prior=sum(1 for i in ids if i in r['X'] and r['X'][i][1]&1),
                   mapped_detail=sum(1 for i in ids if i in r['X'] and r['X'][i][1]&2),
                   reused=sum(r['U'][i][1] for i in ids if i in r['U']))
    details.update(link_frames=len(submitted), replaced=len(ids)-len(qids),
                   unseen=counts['G']-counts['P'],zero_time=sum(i in r['z'] for i in ids),
                   deadline_miss=sum(v<0 for v in stats['deadline_margin']),
                   within_1ms=sum(abs(v)<=1000 for v in stats['prediction_error']),
                   fresh=sum(r['D'][i][0] > r['H'][r['A'][i][1]][0] for i in submitted))
    details.update(decisions=len(flags), paced=sum(bool(f&32) for f in flags),
                   early=sum(bool(f&1) for f in flags), pending=sum(bool(f&2) for f in flags),
                   bypass=sum(bool(f&24) for f in flags), measured_pairs=len(shown)-1,
                   shown_span=shown[-1]-shown[0])
    # The old A...L interval includes the lock used to select the freshest
    # frame. New traces bracket only the call in A...a. A blocked acquire
    # can start before the winning frame's D timestamp.
    if r['a'] or r['d']:
        measured=set(ids)
        acquired=sorted(measured.intersection(r['a']))
        check(set(acquired)==measured.intersection(r['A'])==measured.intersection(r['d']),
              'missing drawable samples')
        check(set(qids).issubset(acquired) and all(
            r['A'][i][0]==r['d'][i][0]<=r['a'][i][0] and
            (r['d'][i][1]&~16) in (2,3) for i in acquired), 'invalid acquisition')
        check(all(r['a'][i][1]==1 and r['a'][i][0]<=r['L'][i][0] and
                  r['D'][i][0]<=r['L'][i][0] for i in qids), 'invalid drawable order')
        check(all(r['p'].get(i,(0,0))[1] for i in ids if i in r['P']), 'missing display callback')
        waits={i:r['a'][i][0]-r['A'][i][0] for i in acquired}
        stats['acquire']=list(waits.values())
        stats['exposed']=[max(0,r['a'][i][0]-max(r['D'][i][0],r['A'][i][0])) for i in qids]
        stalls=[i for i in acquired if waits[i]>1000]
        prev=[i for i in stalls if i-1 in r['P'] and r['P'][i-1][0]>r['A'][i][0]]
        stats['after_previous']=[r['a'][i][0]-r['P'][i-1][0] for i in prev]
        stats['post_callback']=[r['p'][i][0]-r['P'][i][0] for i in ids if i in r['P']]
        check(not r['r'] or set(qids)==measured.intersection(r['r']), 'missing reserve decisions')
        check(all(v in (0,2,3) for t,v in r['r'].values()), 'invalid depth request')
        check(set(r['h'])==set(r['e']), 'unreleased stress buffer')
        stats['held']=[r['e'][i][0]-t for i,(t,v) in r['h'].items() if i in measured]
        stats['extra_acquire']=[v for i,(t,v) in r['h'].items() if i in measured]
        details.update(stalls_1ms=len(stalls),stalls_5ms=sum(v>5000 for v in waits.values()),
                       prior_pending=len(prev), reserve_decisions=len(measured.intersection(r['r'])),
                       expands=sum(i in measured and v==3 for i,(t,v) in r['r'].items()),
                       shrinks=sum(i in measured and v==2 for i,(t,v) in r['r'].items()),
                       depth3=sum(r['d'][i][1]&15==3 for i in acquired),
                       holds=len(stats['held']),nil_drawable=sum(not r['a'][i][1] for i in acquired))
    predictive_events(r,qids,details,stats)
    signature = [(r['I'][i][0]-r['I'][a][0],r['R'][i][1]) for i in range(a,b+1)]
    layout={}
    if r['s'] or r['w']:
        check(set(r['s'])==set(r['w'])=={0,1}, 'missing window measurements')
        bounds,video=(r['w'][i][1] for i in (0,1))
        start,end=(r['s'][i][1] for i in (0,1))
        check(start==end and start in (159,191), 'full-screen window changed or lost focus')
        check(r['s'][0][0] < r['R'][a][0] < r['R'][b][0] < r['s'][1][0], 'invalid full-screen interval')
        check(0<video>>16<=bounds>>16 and 0<(video&65535)<=(bounds&65535), 'bad content bounds')
        layout=dict(window_points=[bounds>>16,bounds&65535],video_points=[video>>16,video&65535],
                    root_surface=bool(start&32),window_flags=start)
    if r['g'] or r['v'] or r['b'] or r['l'] or r['u']:
        check(bool(r['b'])==bool(r['l'])==bool(r['u']), 'inconsistent screen probe')
        layout['framebuffer']=correlate(r,ids)[0]
    if 'plans' in details:
        layout['predictor']=True
    return details, stats, signature, dict(**layout,events=counts, frame_latency=latency, pacer=active, range_hint=r["F"].get(0,(0,0))[1], options=r['O'][0][1],
                                              display_max_hz=r['W'][0][1])


def summarize(group):
    totals = {k:sum(d[k] for d,_,_,_ in group) for k in group[0][0]}
    arrays = {k:[x for _,s,_,_ in group for x in s[k]] for k in group[0][1]}
    seconds = totals['us']/1e6
    return dict(**totals, fps=round(totals['written']/seconds,3),
                cpu_pct=round(totals['cpu_us']*100/totals['us'],2),
                coverage_pct=round(totals['tiles']*100/(totals['completions']*1620),3),
                callbacks_hz=round(totals['ticks']/seconds,2),
                observed_fps=round(totals['measured_pairs']*1e6/totals['shown_span'],3),
                over_frame=sum(t>16683 for t in arrays['display']),
                gaps_25ms=sum(t>25000 for t in arrays['interval']),
                short_9ms=sum(t<9000 for t in arrays['interval']),
                over_16ms=sum(t>16000 for t in arrays['display']),
                over_25ms=sum(t>25000 for t in arrays['display']),
                **{k+'_ms':dist(v) for k,v in arrays.items()})


def verify_policy(policy, config):
    check(config.get('pacer',0)==int(policy=='adaptive'), 'incorrect adaptive scheduling state')
    check(config.get('predictor',False)==(policy=='predict'),'incorrect prediction state')
    clocks=config.get('framebuffer',{})
    check(clocks.get('probe',False)==(policy in PROBES),'wrong screen sampler')
    if policy in PROBES:
        check(clocks['request_hz']==int(policy[6:]),'wrong display request')
    linked=policy in ('link','link_sync')
    check(config.get('frame_latency',0)==int(linked), 'incorrect display link')
    check(config.get('root_surface',False)==(policy=='surface'), 'wrong root view')
    if policy=='surface':
        check(config['window_points']==config['video_points'] and config['options']&64,
              'surface must be opaque and fill content')
    tuned = linked or policy in PROBES or policy in ('tuned', 'fixed', 'adaptive','surface','spare','reserve','predict')
    hz = min(120,config['display_max_hz'] or 60)
    if policy in PROBES:
        hz = min(hz,int(policy[6:]))
    minimum = min(80,hz) if policy=='tuned' else hz
    check(config['range_hint'] == minimum*1000+hz, 'unexpected ProMotion request')
    flags = (3 if policy in ('triple','spare') else 2) | (48 if tuned else 16 if policy=='pool' else 0)
    flags |= 128 if policy in ('sync','link_sync') else 0
    check(config['options'] & ~64 == flags, 'incorrect render path')


def report(folder):
    plan = json.loads((folder/'plan.json').read_text())
    batches = defaultdict(list)
    profiles = {}
    runs = []
    excluded = {}
    valid = []
    for name, timing, policy, phase in plan['runs']:
        try:
            data = read(folder/name, plan['frames'])
        except NonMonotonicPresentation as error:
            # Stress is independent of the recorded cadences. Leave normal
            # validation strict. A failed hold invalidates the whole control,
            # including its successful counterpart(s), never just one side.
            if timing!='hold':
                raise
            excluded.setdefault(timing,[]).append([name,str(error)])
            continue
        valid.append((name,timing,policy,phase,data))
    for name,timing,policy,phase,data in valid:
        if timing in excluded:
            continue
        check(profiles.setdefault(timing, data[2]) == data[2], "unequal frame inputs")
        check(('window_flags' in data[3])==(plan['size']=='space'), 'wrong window type')
        verify_policy(policy, data[3])
        if 'reserve_decisions' in data[0]:
            d=data[0]
            check(d['reserve_decisions']==(d['completions'] if policy=='reserve' else 0),
                  'wrong reserve mode')
            check(policy in ('reserve','spare','triple') or not d['depth3'], 'unexpected depth')
            check((timing=='hold')==bool(d['holds']), 'unexpected buffer contention')
        batches[timing, policy].append(data)
        runs.append(dict(name=name, timing=timing, policy=policy, phase=phase, **data[3],
                         **summarize([data])))
    combined = {t:{p:summarize(batches[t,p]) for t0,p in batches if t0==t}
                for t in profiles}
    result = dict(order=['p50','p95','p99','max'], combined=combined, runs=runs)
    if excluded:
        result["excluded"]=excluded
    if {p for t,p in batches}=={'fixed','predict'} and not excluded:
        pairs=defaultdict(dict)
        for name,t,p,phase,sample in valid:
            pairs[t,phase].setdefault(p,[]).append(sample)
        if all(set(pair)=={'fixed','predict'} and len(pair['fixed'])==len(pair['predict'])==1
               for pair in pairs.values()):
            check(len({(x[3]['display_max_hz'],x[3]['range_hint'],x[3]['options'],
                        tuple(x[3].get('window_points',[])),tuple(x[3].get('video_points',[])))
                      for _,_,_,_,x in valid})==1, 'inconsistent A/B display')
            result['pooled']={p:summarize([pair[p][0] for pair in pairs.values()])
                              for p in ('fixed','predict')}
            result['delta_predict_minus_fixed']=[]
            for (trace,phase),pair in pairs.items():
                a,b=(summarize(pair[p]) for p in ('fixed','predict'))
                result['delta_predict_minus_fixed'].append(dict(timing=trace,phase=phase,
                    display_ms=[round(y-x,3) for x,y in zip(a['display_ms'],b['display_ms'])],
                    observed_fps=round(b['observed_fps']-a['observed_fps'],3)))
    return result


def show(name, s):
    print(f"{name:24} {s['observed_fps']:6.2f} {s['dropped']:4}  {s['ready_ms'][0]:5.2f}  "
          f"{s['wait_ms'][1]:5.2f}  {s['display_ms'][0]:5.2f} {s['display_ms'][1]:5.2f} "
          f"{s['display_ms'][2]:5.2f}  {s['callbacks_hz']:5.1f} {s['cpu_pct']:4.1f}", flush=True)


def split_space(blob,folder,tests):
    # Persist each finished trial even if the following trial is interrupted.
    stream=iter(blob.splitlines())
    for i,(name,*_) in enumerate(tests):
        check(next(stream,None)==f'BEGIN {i}'.encode(), f'missing trial {i}')
        with (folder/name).open('xb') as out:
            for row in stream:
                if row==f'END {i}'.encode():
                    break
                out.write(row+b'\n')
            else:
                raise ValueError(f'incomplete trial {i}')
    check(next(stream,None) is None, 'extra rows after full-screen sequence')


def trials(order, timings):
    # Alternate inner and outer positions of the measured and unmeasured
    # 0.4 arms. Each trace gets one 60 and one 80 Hz hint control.
    screen = ['fixed','screen120','screen80','screen60','screen120','fixed']
    tests=[]
    for index,t in enumerate(timings):
        sequence=order
        if index%2:
            if order==screen:
                sequence=['screen120','fixed','screen60','screen80','fixed','screen120']
            elif order in (['fixed','predict','predict','fixed'], ['fixed','reserve','reserve','fixed'], ['fixed','surface','surface','fixed']):
                sequence=[order[1],order[0],order[0],order[1]]
        for j,p in enumerate(sequence):
            name=f"{len(tests):02d}-{t}-{p}.rows"
            phase=j//3 if order==screen else j//max(2,len(set(order)))
            tests.append((name,t,p,(phase*4167)%8333))
    return tests


def run(opts):
    folder = opts.out
    app = opts.app.resolve() / 'Contents'
    exe = app/'MacOS/RacksideBench'
    assets = [exe]+sorted((app/'Resources').glob('*'))
    hashes = {f.name:digest(f) for f in assets if f.is_file()}
    check(all(k in hashes for k in ('RacksideBench','Video.metal','scene.rnb')), 'incomplete offline bundle')
    folder.mkdir(parents=True,exist_ok=False)
    if opts.order is None:
        opts.order=['fixed','predict','predict','fixed']
    if opts.size=='space':
        check(set(opts.order)<={'fixed','surface','spare','reserve','predict',*PROBES} and len(opts.timing)*len(opts.order)<=32,
              'space supports up to 32 trials with fixed, surface, spare, reserve, predict and screen probes')
    else:
        check('surface' not in opts.order,'surface requires --size space')
    tests = trials(opts.order,opts.timing)
    plan = dict(frames=opts.frames, size=opts.size, files=hashes, runs=tests)
    if opts.size=='full':
        print('Full-size video window over the desktop. No keyboard or pointer capture.',flush=True)
    (folder/'plan.json').write_text(json.dumps(plan,indent=2)+'\n')
    if opts.size=='space':
        print('Entering macOS full screen. Escape ends the series.',flush=True)
        args=[f'{p},{t},{phase}' for _,t,p,phase in tests]
        env=dict(os.environ,MTL_HUD_ENABLED='0',MTL_HUD_LOG_ENABLED='0')
        result=subprocess.run([exe,'--space',str(opts.frames),*args],env=env,
                          stdout=subprocess.PIPE,timeout=10+len(args)*(4+opts.frames/45))
        split_space(result.stdout,folder,tests)
        result.check_returncode()
        return folder
    for name,t,p,phase in tests:
        path = folder/name
        with path.open('xb') as trace:
            subprocess.run([exe,p,str(opts.frames),t,opts.size,str(phase)],
                           check=True, timeout=15+opts.frames/30, stdout=trace)
        show(name[:-5], summarize([read(path,opts.frames)]))
    return folder


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app',type=Path,default=Path(__file__).resolve().with_name('Rackside Bench.app'))
    parser.add_argument('--out',type=Path,default=Path('results-'+datetime.now().strftime('%Y%m%d-%H%M%S')))
    parser.add_argument('--size',choices=['small','native','full','space'],default='small')
    parser.add_argument('--timing',choices=CADENCES,nargs='+',default=['cachea23','basec23'])
    parser.add_argument('--order',choices=POLICIES,nargs='+')
    parser.add_argument('--frames',type=int,default=540)
    parser.add_argument('--read',type=Path,help='Recompute a completed series, no playback')
    opts = parser.parse_args()
    if not 60<=opts.frames<=1200:
        parser.error("use 60..1200 frames")
    print("                           FPS loss   GPU  wait95   p50   p95   p99   tick  CPU")
    folder = opts.read or run(opts)
    output = report(folder)
    if opts.read is None:
        (folder/'results.json').write_text(json.dumps(output,indent=2)+'\n')
    elif (folder/'results.json').exists():
        check(output==json.loads((folder/'results.json').read_text()), 'saved results differ')
    print('Итого по кадрам, время в мс')
    for t, profiles in output['combined'].items():
        for p,s in profiles.items():
            show(t+' '+p,s)
    if 'pooled' in output:
        print('По всем сопоставленным кадрам')
        for policy,s in output['pooled'].items():
            show(policy,s)
        print('Парные разницы 0.10 минус 0.4, мс и FPS')
        for pair in output['delta_predict_minus_fixed']:
            print(pair['timing'],pair['phase'],pair['display_ms'],pair['observed_fps'])
    if any('framebuffer' in r for r in output['runs']):
        print('После GPU >10 мс · всего / есть промежуточное обновление / предыдущий кадр ещё ждал показа')
        for r in output['runs']:
            fb=r['framebuffer']
            slow=fb['slow']
            passing=slow['passing'] if fb['probe'] else '—'
            print(f"{r['name'][:-5]:24} {slow['count']:4} {passing:>4} {slow['overlap']:4}")
    for t,profiles in output['combined'].items():
        if 'predict' not in profiles: continue
        s=profiles['predict']
        print(f"{t} · прогнозов {s['forecasts']}, ручных вызовов {s['manual']}, "
              f"из них с попыткой раннего показа {s['earlier']}, пропущено {s['manual_dropped']}")
    if (not opts.read and 'pooled' in output and opts.order==['fixed','predict','predict','fixed']
            and len(set(opts.timing))==len(opts.timing) and not output.get('excluded')):
        from plot import plot
        plot(folder,folder/'latency.html')
        print('График по кадрам',folder/'latency.html')
    for timing,errors in output.get('excluded',{}).items():
        print(f'Исключена вся контрольная серия {timing}. {errors}')
    print(folder)
    if output.get('excluded') and not opts.read:
        raise SystemExit(2)


if __name__=='__main__':
    main()
