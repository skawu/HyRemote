#!/usr/bin/env python3
"""Offline field evidence check. Runs on the analysis computer, never on the HMI.
No external packages. No data transmission or modifications to raw evidence.
A PASS means the evidence is structurally usable, not that the product passed.
"""
import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path

# Fixed original field contract, not the shorter software-GL CI timings.
PLAN = [
    ('R0_FIXED',60,0),('R0_NAV',60,0),('R0_RETURN',60,0),
    ('A1_IDLE',60,0),('A1_FIXED1',120,1),('A1_POST1',60,0),
    ('A1_NAV',60,1),('A1_RETURN',60,1),('A1_NAVPOST',60,0),
    ('B_IDLE',60,0),('B_FIXED1',120,1),('B_POST1',60,0),
    ('B_FIXED2',120,1),('B_POST2',60,0),('B_FIXED3',120,1),('B_POST3',60,0),
    ('B_NAV',60,1),('B_RETURN',60,1),('B_NAVPOST',60,0),
    ('A2_IDLE',60,0),('A2_FIXED1',120,1),('A2_POST1',60,0),
]
NS = 10**9

def check(ok, message):
    if not ok:
        raise ValueError(message)

def rows(path):
    data = [json.loads(line) for line in path.read_text(encoding='utf-8').splitlines()]
    check(len(data) >= 2, f'{path.name}: fewer than two records')
    return data

def quantile95(values):
    return sorted(values)[max(0, math.ceil(0.95*len(values))-1)]

def external(path, name, duration, viewers):
    data = rows(path)
    a,b = data[0],data[-1]
    required = ('pid','start_ticks','monotonic_ns','sample_begin_ns','sample_end_ns',
                'realtime_ns','boottime_ns','clk_tck','utime_ticks','stime_ticks','rss_kib',
                'pss_kib','rss_anon_kib','private_dirty_kib','threads','viewers','listeners','sendq_bytes')
    identity = tuple(a[k] for k in ('pid','start_ticks','clk_tck'))
    check(identity[2] > 0, f'{name}: invalid CLK_TCK')
    for i,row in enumerate(data):
        check(row['phase']==name and row['seq']==i, f'{name}: identity/order')
        check(all(type(row[k]) is int and row[k]>=0 for k in required),f'{name}: invalid field')
        check(tuple(row[k] for k in ('pid','start_ticks','clk_tck'))==identity,f'{name}: process identity changed')
        check(row['viewers']==viewers and (row['listeners']==0 if name.startswith('R0_') else row['listeners']>0),f'{name}: connection state')
        check(row['sample_begin_ns']<=row['monotonic_ns']<=row['sample_end_ns'] and row['sample_end_ns']-row['sample_begin_ns']<=NS//2, f'{name}: sampling overhead/time')
        sys=row['system_cpu_ticks']
        check(len(sys)>=8 and all(type(x) is int and x>=0 for x in sys),f'{name}: invalid system CPU')
    span=(b['monotonic_ns']-a['monotonic_ns'])/NS
    check(duration<=span<=duration+3,f'{name}: invalid actual span {span}')
    rates=[]; sys_delta=[]; durations=[]
    for x,y in zip(data,data[1:]):
        dt=(y['monotonic_ns']-x['monotonic_ns'])/NS
        check(0<dt<=2,f'{name}: sample gap {dt}')
        check(y['utime_ticks']>=x['utime_ticks'] and y['stime_ticks']>=x['stime_ticks'],f'{name}: CPU counter reversed')
        rates.append(100*((y['utime_ticks']+y['stime_ticks'])-(x['utime_ticks']+x['stime_ticks']))/identity[2]/dt)
        # Linux aggregate CPU: exclude guest/guest_nice (already included in user/nice).
        cpu=[j-i for i,j in zip(x['system_cpu_ticks'][:8],y['system_cpu_ticks'][:8])]
        check(all(t>=0 for t in cpu) and sum(cpu)>0,f'{name}: system counters invalid')
        sys_delta.append(cpu);durations.append(dt)
    totals=[sum(c[i] for c in sys_delta) for i in range(8)]
    mem={k:{'start':a[k],'end':b[k],'min':min(x[k] for x in data),'max':max(x[k] for x in data),'median':statistics.median(x[k] for x in data)}
         for k in ('rss_kib','pss_kib','rss_anon_kib','private_dirty_kib','threads','sendq_bytes')}
    return {'identity':identity,'bounds_ns':[a['monotonic_ns'],b['monotonic_ns']+1],
            'seconds':span,'samples':len(data),'max_gap_seconds':max(durations),
            'max_sample_ms':max(x['sample_end_ns']-x['sample_begin_ns'] for x in data)/10**6,
            'cpu_one_core_mean':sum(r*d for r,d in zip(rates,durations))/span,
            'cpu_one_core_p50':statistics.median(rates),'cpu_one_core_p95':quantile95(rates),
            'system_cpu_mean':100*(sum(totals)-totals[3]-totals[4])/sum(totals), 'metrics':mem}

def probe(path, arm, phases, names):
    data=rows(path); first=data[0]; pid=first['pid']; previous=None
    for r in data:
        check(r['schema']==2 and r['pid']==pid and r['process_cpu_valid'] is True,f'{arm}: probe schema/PID/CPU invalid')
        check(set(r['stages'])==names,f'{arm}: exact 49-stage set mismatch')
        check(type(r['monotonic_ns']) is int and r['monotonic_ns']>=0 and r['elapsed_ms']>=0 and r['elapsed_ms']<=1800000,f'{arm}: probe clock invalid')
        gl=r['gl_pbo_resources'];check(gl['available'] is True,f'{arm}: GL resource proof unavailable')
        gl_keys=('buffers_created','buffers_deleted','workers_created','workers_retired','invalidations')
        check(all(type(gl[k]) is int and gl[k]>=0 for k in gl_keys),f'{arm}: invalid GL counter')
        for stage,v in r['stages'].items():
            check(all(type(v[k]) is int and v[k]>=0 for k in ('calls','cpu_ns','wall_ns','bytes','cpu_samples_missing')),f'{arm}: stage invalid {stage}')
            check(v['cpu_samples_missing']==0,f'{arm}: CPU samples missing {stage}')
        if previous is not None:
            check(r['monotonic_ns']>previous['monotonic_ns'] and r['elapsed_ms']>=previous['elapsed_ms'] and r['process_cpu_ns']>=previous['process_cpu_ns'],f'{arm}: nonmonotone probe clock/CPU')
            check(all(gl[k]>=previous['gl_pbo_resources'][k] for k in gl_keys),f'{arm}: nonmonotone GL counter')
            for stage,v in r['stages'].items():
                check(all(v[k]>=previous['stages'][stage][k] for k in ('calls','cpu_ns','wall_ns','bytes','cpu_samples_missing')),f'{arm}: counter reversed {stage}')
        previous=r
    coverage={}
    for name,ext in phases.items():
        if not name.startswith(arm+'_'): continue
        check(ext['identity'][0]==pid,f'{name}: probe vs external PID')
        a,b=ext['bounds_ns']; inside=[r for r in data if a<=r['monotonic_ns']<b]
        check(len(inside)>=2,f'{name}: probe missing window')
        ts=[r['monotonic_ns'] for r in inside]
        gaps=[ts[0]-a,b-ts[-1]]+[y-x for x,y in zip(ts,ts[1:])]
        check(max(gaps)<=2*NS,f'{name}: probe window incomplete, gap {max(gaps)/NS:.3f}s')
        f,l=inside[0],inside[-1]
        coverage[name]={'samples':len(inside),'max_gap_seconds':max(gaps)/NS,'first_ns':ts[0],'last_ns':ts[-1],
                        'probe_cpu_one_core_mean':100*(l['process_cpu_ns']-f['process_cpu_ns'])/(ts[-1]-ts[0]),
                        'gl_resources_end':l['gl_pbo_resources']}
    return coverage

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory',type=Path,help='Local evidence directory, not production filesystem')
    parser.add_argument('--output',type=Path,required=True,help='New audit JSON outside evidence directory')
    args=parser.parse_args(); root=args.directory.resolve(); output=args.output.resolve()
    check(root.is_dir() and output!=root and root not in output.parents and not output.exists(),'output must be a new file outside evidence directory')
    errors=[]; reports={}; identities={}; last_end=None
    for name,duration,viewers in PLAN:
        try:
            check(not (root/(name+'.partial.jsonl')).exists(),f'{name}: partial evidence exists')
            r=external(root/(name+'.jsonl'),name,duration,viewers)
            arm=name.split('_')[0]
            check(arm not in identities or identities[arm]==r['identity'],f'{name}: PID changed within arm')
            check(last_end is None or r['bounds_ns'][0]>=last_end,f'{name}: phases overlap/out of order')
            identities[arm]=r['identity'];last_end=r['bounds_ns'][1];reports[name]=r
        except (OSError,ValueError,KeyError,TypeError,IndexError) as e: errors.append(str(e))
    coverage={}
    names=set(json.loads(Path(__file__).with_name('probe-stages.json').read_text(encoding='utf-8')))
    check(len(names)==49,'kit stage definition invalid')
    for arm in ('A1','B','A2'):
        try:coverage.update(probe(root/(arm+'-probe.jsonl'),arm,reports,names))
        except (OSError,ValueError,KeyError,TypeError,IndexError) as e:errors.append(str(e))
    manifest=[]
    for p in sorted(root.rglob('*')):
        if p.is_file() and not p.is_symlink():
            raw=p.read_bytes();manifest.append({'path':p.relative_to(root).as_posix(),'size':len(raw),'sha256':hashlib.sha256(raw).hexdigest(),'lines':raw.count(b'\n') if p.suffix in ('.jsonl','.log','.txt','.csv','.tsv') else None})
    result={'status':'EVIDENCE_STRUCTURAL_PASS_NOT_PRODUCT_PASS' if not errors else 'INCOMPLETE_OR_INVALID',
            'errors':errors,'phase_count':len(reports),'phases':reports,'probe_coverage':coverage,'manifest':manifest}
    output.write_text(json.dumps(result,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(result['status'],len(reports),'of',len(PLAN),'phases',len(errors),'errors; output:',output)
    return 0 if not errors else 2

if __name__=='__main__':
    raise SystemExit(main())
