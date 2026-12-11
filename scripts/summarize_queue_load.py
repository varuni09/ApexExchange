#!/usr/bin/env python3
import csv, pathlib, statistics, sys
from collections import Counter, defaultdict
root=pathlib.Path(sys.argv[1])
def rows(p):
    with p.open(newline='') as f: return list(csv.DictReader(f))
def validate(r,p):
    n,a,x=(int(r[k]) for k in ('operations','admitted','rejected'))
    if not (a>0 and x>=0 and a+x==n): raise ValueError(f'accounting: {p}')
    totals=Counter()
    for h in rows(p):
        count=int(h['count'])
        if count<=0 or int(h['upper_ns'])<int(h['lower_ns']): raise ValueError(p)
        totals[h['metric']]+=count
    if totals != {'service':a,'queue':a,'response':a,'arrival_late':n}: raise ValueError(f'histogram: {p}: {totals}')
    for metric in totals:
        q=[int(r[f'{metric}_{s}_ns']) for s in ('p50','p95','p99','p999','p9999','max')]
        if q!=sorted(q) or q[0]<0: raise ValueError(f'percentiles: {p}')
    return 100*x/n
smoke,=rows(root/'smoke.csv'); validate(smoke,root/'smoke-histogram.csv')
groups=defaultdict(list); seen=set()
for r in rows(root/'runs.csv'):
    keys=tuple(r[k] for k in ('pattern','seed','offered_per_sec','capacity','rep','mode'))
    if keys in seen: raise ValueError(f'duplicate {keys}')
    seen.add(keys); r['reject_pct']=validate(r,root/'histograms'/('-'.join(keys)+'.csv'))
    groups[(r['pattern'],int(r['offered_per_sec']),int(r['capacity']),r['mode'])].append(r)
if not groups: raise ValueError('no measured runs')
for k in seen:
    if (*k[:-1], 'final' if k[-1]=='baseline' else 'baseline') not in seen: raise ValueError(f'unpaired {k}')
lines=['# Bounded-queue fixed-arrival experiment','',f'{len(seen)} measured runs; FIFO, accounting, invariants, admitted-stream replay and histogram checks completed.','',f"Stall smoke: admitted {smoke['admitted']}, rejected {smoke['rejected']}, response max {smoke['response_max_ns']} ns. A stall can cause drops; the precise count depends on scheduling.",'','Latency percentiles describe admitted commands only. Rejections are reported separately; lower latency with more drops is not necessarily better. No network or durability is measured. Queue time includes publication and dequeue overhead. Medians of run statistics, not pooled observations.','', '| Pattern | Offered/s | Capacity | Mode | Runs | Completed/s | Rejected % | Arrival late p99 ns | Queue p99 ns | Service p99 ns | Response p99 ns | Response p99.99 ns |','|---|---:|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|']
for (pattern,rate,cap,mode),rs in sorted(groups.items()):
    med=lambda k: statistics.median(float(r[k]) for r in rs)
    lines.append(f'| {pattern} | {rate:,} | {cap:,} | {mode} | {len(rs)} | {med("completed_per_sec"):,.0f} | {med("reject_pct"):.3f} | '+ ' | '.join(f'{med(k):,.0f}' for k in ('arrival_late_p99_ns','queue_p99_ns','service_p99_ns','response_p99_ns','response_p9999_ns'))+' |')
(root/'SUMMARY.md').write_text('\n'.join(lines)+'\n')
