#!/usr/bin/env python3
import csv, statistics as st, sys, math
from pathlib import Path
p=Path(sys.argv[1]); rows=list(csv.DictReader((p/'runs.csv').open())); keys=set(); groups={}; cases={}
if not rows: raise SystemExit('empty results')
for r in rows:
    key=tuple(r[k] for k in ('rep','pattern','seed','symbols','workers','capacity','offered_rate','attempted','affinity'))
    if key in keys or r['verification']!='exact': raise SystemExit(f'invalid row: {key}')
    keys.add(key); n,a,b=map(lambda k:int(r[k]),('attempted','admitted','rejected')); w=int(r['workers']); c=int(r['capacity']); rate=int(r['offered_rate'])
    elapsed=int(r['elapsed_ns']); producer=int(r['producer_ns']); completed=float(r['completed_per_s']); ps=[int(r[k]) for k in ('response_p50_ns','response_p99_ns','response_p999_ns','response_p9999_ns')]
    if not (n>0 and 0<a<=n and a+b==n and b>=0 and 0<producer<=elapsed and math.isclose(completed,a*1e9/elapsed,rel_tol=1e-5) and 0<int(r['peak_queue_estimate'])<=c and 0<int(r['max_worker_commands'])<=a and ps==sorted(ps) and ps[0]>=0): raise SystemExit(f'accounting/timing failure: {key}')
    case=tuple(r[k] for k in ('rep','pattern','seed','symbols','capacity','offered_rate','attempted','affinity')); cases.setdefault(case,set()).add(w)
    groups.setdefault((r['pattern'],c,rate,w),[]).append(r)
workers={int(r['workers']) for r in rows}
if 1 not in workers or any(v!=workers for v in cases.values()): raise SystemExit('incomplete worker comparisons')
lines=['# Phase 14B — Live bounded sharded matching','',f'{len(rows)} runs; {sum(int(r["attempted"]) for r in rows):,} attempted; {sum(int(r["admitted"]) for r in rows):,} admitted; {sum(int(r["rejected"]) for r in rows):,} rejected. All reported exact admitted-stream replay.','', '| Pattern | Queue per shard | Offered/s | Workers | Runs | Completed/s | Rejection % | Response p99 µs | Queue p99 µs | Ingress lag p99 µs |','|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
for (pattern,c,rate,w),rs in sorted(groups.items()):
    med=lambda k:st.median(float(r[k]) for r in rs)
    reject=st.median(100*int(r['rejected'])/int(r['attempted']) for r in rs)
    lines.append(f'| {pattern} | {c} | {rate:,} | {w} | {len(rs)} | {med("completed_per_s"):,.0f} | {reject:.2f}% | {med("response_p99_ns")/1000:.2f} | {med("queue_p99_ns")/1000:.2f} | {med("ingress_lag_p99_ns")/1000:.2f} |')
lines+=['','Throughput includes producer scheduling, live routing, queueing, processing, per-command outcome recording and final drain/join. Response latency is measured from scheduled arrival to recorded completion for admitted commands only. Rejected orders are not submitted. Queue delay includes enqueue overhead; queue peak is a producer-side estimate, not an exact simultaneous occupancy. Different configurations may admit different streams. No network, persistence, global execution order or cross-instrument risk is included.','']
(p/'SUMMARY.md').write_text('\n'.join(lines)); print('\n'.join(lines))
