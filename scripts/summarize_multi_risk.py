#!/usr/bin/env python3
import csv
from collections import defaultdict
from pathlib import Path
import sys
p = Path(sys.argv[1])
with (p / 'runs.csv').open() as f:
    rows = list(csv.DictReader(f))
if not rows:
    raise ValueError('no runs')
fields = ('admitted', 'invalid', 'unknown', 'position', 'gross', 'open', 'turnover', 'capacity')
groups = defaultdict(list)
keys = set()
for r in rows:
    key = tuple(r[k] for k in ('mode', 'seed', 'epoch', 'workers'))
    if key in keys:
        raise ValueError(f'duplicate run {key}')
    keys.add(key)
    n, e = int(r['attempted']), int(r['epoch'])
    if n <= 0 or e <= 0 or int(r['epochs']) != (n + e - 1)//e or r['verification'] != 'exact':
        raise ValueError(f'invalid verification {key}')
    if any(int(r[f]) < 0 for f in fields) or sum(int(r[f]) for f in fields) != n:
        raise ValueError(f'command accounting failed {key}')
    if int(r['cancels']) < 0 or int(r['cancels']) > int(r['admitted']) or int(r['trades']) < 0:
        raise ValueError(f'invalid execution counts {key}')
    groups[key[:3]].append(r)
for key, rr in groups.items():
    if len({tuple(int(r[k]) for k in ('attempted', 'epochs', *fields, 'cancels', 'trades')) for r in rr}) != 1:
        raise ValueError(f'worker-dependent outcomes {key}')
# Each executable run also checks every outcome, trade and final ordered snapshot against serial replay.
lines = ['# Phase 14D — Epoch-based multi-instrument risk', '',
         f'{len(rows)} runs; {sum(int(r["attempted"]) for r in rows):,} attempted commands; {len(groups)} matching mode/seed/epoch groups. All reported exact serial replay.', '',
         '| Mode | Runs | Attempted | Admitted | Invalid | Unknown | Position | Gross | Open | Turnover | Capacity | Cancels | Trades |',
         '|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
for mode in sorted({r['mode'] for r in rows}):
    rr = [r for r in rows if r['mode'] == mode]
    vals = [sum(int(r[k]) for r in rr) for k in ('attempted', *fields, 'cancels', 'trades')]
    lines.append('| ' + ' | '.join([mode, str(len(rr)), *(f'{v:,}' for v in vals)]) + ' |')
lines += ['', 'Counts include repeated worker configurations. Admitted cancels can be no-ops if their orders were already filled or cancelled earlier in the same epoch.', 'All risk credit from fills/cancels becomes available only in the following epoch. Epoch size changes admission semantics. Elapsed time includes auditing and barrier synchronization, not serial replay; it is not a low-latency throughput benchmark.', 'This is a separate lab, not a network-connected gateway. No persistent state or cross-instrument transactions.']
text = '\n'.join(lines) + '\n'
(p / 'SUMMARY.md').write_text(text)
print(text)
