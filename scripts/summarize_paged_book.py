import csv, math, statistics, sys
from collections import defaultdict
from pathlib import Path
out=Path(sys.argv[1])
with (out/'runs.csv').open() as f:
    rows=list(csv.DictReader(f))
if not rows: raise SystemExit('no measured runs')
pairs=defaultdict(dict); groups=defaultdict(list)
for r in rows:
    key=tuple(r[k] for k in ('pattern','width','seed','rep'))
    mode=r['mode']
    if mode not in ('bitmap','paged') or mode in pairs[key]: raise SystemExit(f'invalid duplicate run: {key}')
    if int(r['new_calls']) or int(r['delete_calls']): raise SystemExit(f'allocation observed: {key}')
    if int(r['operations'])<=0 or int(r['elapsed_ns'])<=0 or not math.isfinite(float(r['completed_per_sec'])) or float(r['completed_per_sec'])<=0: raise SystemExit(f'invalid timing: {key}')
    if sorted(int(r[k]) for k in ('p50_ns','p99_ns','p999_ns','p9999_ns','max_ns'))!=[int(r[k]) for k in ('p50_ns','p99_ns','p999_ns','p9999_ns','max_ns')]: raise SystemExit(f'invalid percentiles: {key}')
    pairs[key][mode]=r; groups[r['pattern'],int(r['width']),mode].append(r)
for key,p in pairs.items():
    if set(p)!= {'bitmap','paged'}: raise SystemExit(f'missing pair {key}')
    if any(p['bitmap'][k]!=p['paged'][k] for k in ('operations','trades','filled','accepted','cancels','resting')): raise SystemExit(f'aggregate mismatch {key}')
lines=['# Sparse paged order book evidence','',f'{len(rows)} runs, {len(pairs)} paired aggregate comparisons, {sum(int(r["operations"]) for r in rows):,} measured commands. All pairs agree; zero observed replacement C++ allocation and deallocation calls.','','Run-level medians. Estimated book bytes exclude external command and trade buffers and allocator metadata. RSS is whole-process peak. Timing includes per-command clock reads and allocation-probe instrumentation; not bare-metal or wire-to-wire latency.','', '| Pattern | Width | Backend | Runs | Pages/side budget | Estimated book bytes | Peak RSS KiB | Commands/s | P50 ns | P99 ns | P99.9 ns | P99.99 ns |','|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
for (pattern,width,mode),rs in sorted(groups.items()):
    med=lambda k: statistics.median(float(r[k]) for r in rs)
    lines.append(f'| {pattern} | {width:,} | {mode} | {len(rs)} | {med("pages_per_side"):,.0f} | {med("estimated_book_bytes"):,.0f} | {med("peak_rss_kib"):,.1f} | {med("completed_per_sec"):,.0f} | {med("p50_ns"):,.1f} | {med("p99_ns"):,.1f} | {med("p999_ns"):,.1f} | {med("p9999_ns"):,.1f} |')
(out/'SUMMARY.md').write_text('\n'.join(lines)+'\n'); print('\n'.join(lines))
