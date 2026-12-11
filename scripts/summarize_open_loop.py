import csv, statistics, sys
from collections import defaultdict
from pathlib import Path
p=Path(sys.argv[1]); groups=defaultdict(list)
with (p/'runs.csv').open() as f:
    for r in csv.DictReader(f):
        groups[(r['pattern'],int(r['seed']),int(r['offered_per_sec']),r['mode'])].append(r)
assert groups, 'no benchmark rows'
fields=['completed_per_sec','service_p99_ns','waiting_p99_ns','response_p50_ns','response_p99_ns','response_p999_ns','response_p9999_ns','response_max_ns']
lines=['# Fixed-arrival saturation experiment','','Medians of run-level statistics, grouped by seed. Not pooled percentiles. In-process scheduled-arrival model; not TCP or a separate producer. All commands are drained, including late commands.','', '| Pattern | Seed | Offered/s | Mode | Runs | Completed/s | Service p99 ns | Waiting p99 ns | Response p50 ns | Response p99 ns | Response p99.9 ns | Response p99.99 ns | Response max ns |','|---|---:|---:|---|---:|'+'---:|'*len(fields)]
for (pattern,seed,rate,mode), rows in sorted(groups.items()):
    for r in rows:
        name=f'{pattern}-{seed}-{rate}-{r["rep"]}-{mode}.csv'
        counts=defaultdict(int)
        with (p/'histograms'/name).open() as f:
            for h in csv.DictReader(f): counts[h['metric']]+=int(h['count'])
        assert counts=={m:int(r['operations']) for m in ('service','waiting','response')},name
    med=[statistics.median(float(r[k]) for r in rows) for k in fields]
    lines.append('| '+' | '.join(map(str,[pattern,seed,rate,mode,len(rows)]+[f'{x:,.0f}' for x in med]))+' |')
(p/'SUMMARY.md').write_text('\n'.join(lines)+'\n')
