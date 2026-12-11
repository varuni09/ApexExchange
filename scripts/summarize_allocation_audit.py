#!/usr/bin/env python3
import csv
import statistics
import sys
from collections import defaultdict
from pathlib import Path

out = Path(sys.argv[1])
with (out / 'runs.csv').open(newline='') as f:
    rows = list(csv.DictReader(f))
if not rows:
    raise SystemExit('empty evidence')
keys = ('pattern', 'seed', 'width', 'operations', 'preinitialized')
results = ('trades', 'filled', 'accepted', 'cancels', 'resting')
metrics = ('new_calls', 'new_bytes', 'delete_calls', 'minor_faults', 'major_faults', 'peak_rss_kib')
matched = defaultdict(list)
groups = defaultdict(list)
for r in rows:
    if r['mode'] not in {'map', 'final', 'scan', 'bitmap'} or r['preinitialized'] not in {'0', '1'}:
        raise SystemExit(f'invalid row: {r}')
    if any(int(r[k]) < 0 for k in metrics + results):
        raise SystemExit(f'negative metric: {r}')
    if r['mode'] in {'scan','bitmap'} and any(int(r[k]) for k in metrics[:3]):
        raise SystemExit(f'dense allocation violation: {r}')
    matched[tuple(r[k] for k in keys)].append(r)
    groups[(r['mode'], r['preinitialized'])].append(r)
for k, g in matched.items():
    if len(g) != 4 or {r['mode'] for r in g} != {'map','final','scan','bitmap'} or len({tuple(r[m] for m in results) for r in g}) != 1:
        raise SystemExit(f'missing, duplicate, or inconsistent matched workload: {k}')
# Compare both initialization configurations, not just the four backends within one.
paired = defaultdict(list)
for k,g in matched.items():
    paired[k[:-1]].append((k[-1], tuple(g[0][m] for m in results)))
for k,g in paired.items():
    if len(g)!=2 or {r[0] for r in g}!={'0','1'} or g[0][1]!=g[1][1]:
        raise SystemExit(f'initialization pair mismatch: {k}')
lines = ['# Allocation and capacity audit', '', f'{len(rows)} runs, {len(matched)} four-way comparisons, {sum(int(r["operations"]) for r in rows):,} measured commands. All aggregate results agree. All dense runs observed zero replacement C++ allocation and deallocation calls.', '', 'Median run counts (not latency measurements). Preinitialized means the trade vector was resized and cleared before measurement, not a guarantee of physical prefaulting. Minor/major faults are process-wide changes over the processing loop. RSS is whole-process peak, not book-only storage. Direct malloc/mmap and exception runtime allocations are not covered by this probe.', '', '| Backend | Trade buffer preinitialized | Runs | New calls | New bytes | Delete calls | Minor faults | Major faults | Peak RSS KiB |', '|---|---:|---:|---:|---:|---:|---:|---:|---:|']
for (mode, init), g in sorted(groups.items()):
    m = [statistics.median(int(r[k]) for r in g) for k in metrics]
    lines.append(f'| {mode} | {init} | {len(g)} | ' + ' | '.join(f'{v:,.1f}' if v%1 else f'{int(v):,}' for v in m) + ' |')
text = '\n'.join(lines)+'\n'
(out/'SUMMARY.md').write_text(text)
print(text)
