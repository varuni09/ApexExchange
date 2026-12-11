import csv
import statistics
import sys
from collections import defaultdict
from pathlib import Path

out = Path(sys.argv[1])
with (out / 'runs.csv').open() as f:
    rows = list(csv.DictReader(f))
if not rows:
    raise ValueError('No benchmark runs')
seen = set()
groups = defaultdict(list)
keys = ['rep', 'mode', 'seed', 'workers', 'ingress_cap', 'completion_cap', 'mailbox_cap', 'rate', 'attempted', 'affinity']
for row in rows:
    key = tuple(row[k] for k in keys)
    if key in seen:
        raise ValueError('Duplicate run')
    seen.add(key)
    n, a, q, c, d, u, dc = (int(row[k]) for k in ('attempted', 'admitted', 'queue_reject', 'closed_reject', 'delivered', 'undeliverable', 'disconnected'))
    if min(n,a,q,c,d,u,dc)<0 or n!=a+q+c or a!=d+u or row['verification']!='exact':
        raise ValueError(f'Accounting/replay failure: {key}')
    if row['mode']=='healthy' and (c or u or dc):
        raise ValueError('Healthy client lost replies')
    if row['mode'] not in ('healthy','stalled') or dc>1:
        raise ValueError('Invalid mode or disconnect count')
    groups[tuple(row[k] for k in ('mode','workers','ingress_cap','completion_cap','mailbox_cap','rate'))].append(row)
for key in seen:
    opposite = list(key); opposite[1] = 'stalled' if key[1]=='healthy' else 'healthy'
    if tuple(opposite) not in seen:
        raise ValueError(f'Missing paired mode: {key}')
totals = {k:sum(int(r[k]) for r in rows) for k in ('attempted','admitted','queue_reject','closed_reject','delivered','undeliverable')}
lines = ['# Phase 14C — Bounded response dispatch', '', f'{len(rows)} runs; ' + '; '.join(f'{v:,} {k}' for k,v in totals.items()) + '. All reported exact admitted-stream replay.', '', '| Mode | Workers | Ingress | Completion | Mailbox | Offered/s | Runs | Completed/s | Queue reject % | Closed reject % | Undeliverable | Delivered P99 µs | Dispatch P99 µs |', '|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
for key, g in sorted(groups.items(),key=lambda kv:(kv[0][0],*map(int,kv[0][1:]))):
    med=lambda k: statistics.median(float(r[k]) for r in g)
    frac=lambda k: statistics.median(100*int(r[k])/int(r['attempted']) for r in g)
    lines.append('| '+' | '.join([*key,str(len(g)),f'{med("completed_per_s"):,.0f}',f'{frac("queue_reject"):.2f}',f'{frac("closed_reject"):.2f}',f'{med("undeliverable"):.1f}',f'{med("delivered_p99_ns")/1000:.2f}',f'{med("dispatch_p99_ns")/1000:.2f}'])+' |')
lines.extend(['','Healthy sinks are simulated by the dispatcher; delivery means in-process sink consumption, not TCP delivery. Undeliverable replies correspond to already executed commands and are not rolled back. Latency percentiles exclude rejected and undeliverable commands (dispatch delay includes all admitted commands); zero samples report zero. Different runs may admit different commands.'])
(out/'SUMMARY.md').write_text('\n'.join(lines)+'\n')
print('\n'.join(lines[:3]))
