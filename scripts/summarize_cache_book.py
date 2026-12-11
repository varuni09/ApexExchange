#!/usr/bin/env python3
import csv, collections, statistics, pathlib, sys
out=pathlib.Path(sys.argv[1]); rows=list(csv.DictReader((out/'runs.csv').open()))
if not rows: raise SystemExit('no measurements')
paired=collections.defaultdict(list); groups=collections.defaultdict(list); seen=set()
for r in rows:
    key=tuple(r[k] for k in ('pattern','width','seed','rep')); mode=r['mode']
    if (key,mode) in seen: raise SystemExit('duplicate measurement')
    seen.add((key,mode)); paired[key].append(r); groups[(r['pattern'],int(r['width']),mode)].append(r)
    if int(r['operations'])<=0 or float(r['completed_per_sec'])<=0: raise SystemExit('invalid measurement')
    vals=[int(r[k]) for k in ('p50_ns','p95_ns','p99_ns','p999_ns','p9999_ns','max_ns')]
    if vals!=sorted(vals): raise SystemExit('invalid percentiles')
for key,rs in paired.items():
    if {r['mode'] for r in rs}!={'map','final','scan','bitmap'}: raise SystemExit(f'incomplete comparison {key}')
    signatures={tuple(r[k] for k in ('operations','trades','filled','accepted','cancels','resting')) for r in rs}
    if len(signatures)!=1: raise SystemExit(f'aggregate mismatch {key}')
lines=['# Cache-aware order book experiment','',f'{len(rows)} measured runs; {len(paired)} matched four-way comparisons. All aggregate results agree. See verification.log for per-command checks.','', 'Median of run-level statistics (not pooled latency). Throughput includes clock instrumentation and loop bookkeeping. Peak RSS is whole-process high-water memory, not book-only memory. Estimated book bytes are provided only for dense variants; 0 in CSV means not measured.','', '| Pattern | Tick width | Backend | Runs | Commands/s | P50 ns | P99 ns | P99.9 ns | P99.99 ns | Peak RSS KiB | Estimated book bytes |','|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|']
for (pat,width,mode), rs in sorted(groups.items()):
    def med(k): return statistics.median(float(r[k]) for r in rs)
    vals=[f'{med(k):,.0f}' for k in ('completed_per_sec','p50_ns','p99_ns','p999_ns','p9999_ns','peak_rss_kib')]
    mem=f'{med("estimated_book_bytes"):,.0f}' if mode in ('scan','bitmap') else 'not measured'
    lines.append('| '+' | '.join([pat,f'{width:,}',mode,str(len(rs)),*vals,mem])+' |')
(out/'SUMMARY.md').write_text('\n'.join(lines)+'\n')
print('\n'.join(lines[:5]))
