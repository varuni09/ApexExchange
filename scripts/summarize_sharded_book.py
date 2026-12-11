#!/usr/bin/env python3
import csv, statistics as st, sys
from pathlib import Path
p = Path(sys.argv[1])
rows = list(csv.DictReader((p/'runs.csv').open()))
if not rows: raise SystemExit('empty benchmark')
keys = set(); groups = {}; by_case = {}
for r in rows:
    key = tuple(r[k] for k in ('pattern','seed','symbols','workers','commands','affinity','rep'))
    if key in keys or r['verification'] != 'exact': raise SystemExit(f'invalid row {key}')
    keys.add(key)
    n, w = int(r['commands']), int(r['workers'])
    if not (0 < int(r['max_worker_commands']) <= n and w > 0 and float(r['commands_per_s']) > 0 and int(r['elapsed_ns']) > 0): raise SystemExit('bad measurement')
    case = tuple(r[k] for k in ('pattern','seed','symbols','commands','affinity','rep'))
    agg = tuple(r[k] for k in ('trades','filled','resting'))
    d = by_case.setdefault(case, {})
    d[w] = (float(r['commands_per_s']),agg)
    groups.setdefault((r['pattern'],w),[]).append(r)
workers = {int(r['workers']) for r in rows}
if 1 not in workers: raise SystemExit('missing one-worker baseline')
for case, d in by_case.items():
    if set(d) != workers or len({a for _,a in d.values()}) != 1: raise SystemExit(f'configuration mismatch: {case}')
lines = ['# Phase 14A — Offline sharded matching','',f'{len(rows)} runs; {sum(int(r["commands"]) for r in rows):,} measured commands; {len(by_case)} matched workload groups.', '', 'Every timed run passed exact per-command and per-symbol serial replay verification in the C++ executable. CSV aggregate checks also passed.', '', '| Pattern | Workers | Runs | Median commands/s | Median paired speedup vs 1 worker | Median busiest-worker share |','|---|---:|---:|---:|---:|---:|']
for (pattern,w), rs in sorted(groups.items()):
    speedups = [d[w][0]/d[1][0] for case,d in by_case.items() if case[0]==pattern]
    share = st.median(int(r['max_worker_commands'])/int(r['commands']) for r in rs)
    lines.append(f'| {pattern} | {w} | {len(rs)} | {st.median(float(r["commands_per_s"]) for r in rs):,.0f} | {st.median(speedups):.3f}x | {share:.2%} |')
lines += ['', 'Timing includes worker wake-up, book operations, outcome and trade recording, and thread join; it excludes setup, partitioning, serial verification, networking, persistence, risk and live queueing. The hot workload intentionally concentrates about 90% of ingress on one symbol. No global cross-symbol execution order is claimed.', '']
(p/'SUMMARY.md').write_text('\n'.join(lines))
print('\n'.join(lines))
