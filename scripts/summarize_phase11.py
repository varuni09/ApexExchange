#!/usr/bin/env python3
"""Summarize per-run latency logs; fail on incomplete data or trade-count drift."""
import csv
import re
import statistics as stats
import sys
from pathlib import Path

root = Path(sys.argv[1])
expected_runs = int(sys.argv[2])
fields = ('ops_per_sec', 'p50_ns', 'p95_ns', 'p99_ns', 'p999_ns', 'max_ns', 'trades', 'minor_faults')
pattern = re.compile(r'^\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+trades=(\d+)\s+minflt=(\d+)\s*$', re.M)
rows = []
for seed in (42, 123, 2027):
    for batch in (1, 2, 3):
        for mode in ('baseline', 'final'):
            path = root / f'latency-{seed}-{batch}-{mode}.txt'
            matches = pattern.findall(path.read_text())
            if [int(m[0]) for m in matches] != list(range(1, expected_runs + 1)):
                raise SystemExit(f'Incomplete or unexpected runs: {path.name}')
            for match in matches:
                rows.append(dict(seed=seed, batch=batch, mode=mode, run=int(match[0]), **dict(zip(fields, map(int, match[1:])))))
for seed in (42, 123, 2027):
    counts = {r['trades'] for r in rows if r['seed'] == seed}
    if len(counts) != 1:
        raise SystemExit(f'Trade count mismatch at seed {seed}: {sorted(counts)}')
with (root / 'latency-runs.csv').open('w', newline='') as f:
    writer = csv.DictWriter(f, fieldnames=['seed', 'batch', 'mode', 'run', *fields])
    writer.writeheader()
    writer.writerows(rows)
lines = ['# Phase 11 reproduction results', '', 'See environment.txt for commit, platform and CPU affinity. These are synthetic mixed workloads; each latency sample includes clock overhead. Values below summarize run-level statistics, not pooled operation samples.', '', 'Trade counts agree across all runs for each seed. Equal counts alone do not establish identical executions; see ctest.log for correctness tests.', '', '| Seed | Metric | Baseline median [min–max] | Final median [min–max] | Change in median |', '|---|---|---:|---:|---:|']
for seed in (42, 123, 2027):
    for metric in fields[:6]:
        a = [r[metric] for r in rows if r['seed'] == seed and r['mode'] == 'baseline']
        b = [r[metric] for r in rows if r['seed'] == seed and r['mode'] == 'final']
        ma, mb = stats.median(a), stats.median(b)
        change = f'{(mb/ma-1)*100:+.1f}%' if ma else 'n/a'
        fmt = lambda xs: f'{stats.median(xs):,.1f} [{min(xs):,}–{max(xs):,}]'
        lines.append(f'| {seed} | {metric} | {fmt(a)} | {fmt(b)} | {change} |')
lines += ['', 'Higher throughput and lower latency are desirable. Median changes are descriptive; no statistical significance is claimed. Cloud VM results do not establish bare-metal performance. Hardware counters, if available, cover the full process rather than the matching loop alone.']
(root / 'SUMMARY.md').write_text('\n'.join(lines) + '\n')
print('\n'.join(lines))
