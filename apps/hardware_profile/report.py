#!/usr/bin/env python3
import csv,json,pathlib,statistics,sys
p=pathlib.Path(sys.argv[1]); rows=list(csv.DictReader((p/'pinned.csv').open()))
print('Pinned historical visible-book maintenance (timed loop only):')
for b in ('native','flat'):
 x=[float(r['events_per_second']) for r in rows if r['backend']==b];print(f'{b}: median {statistics.median(x):.0f} events/s; runs={len(x)}')
print('perf stat scope: whole process, not matching-loop-only. Unsupported/multiplexed values are not inferred.')
required={'cycles','instructions','cache-references','cache-misses','branches','branch-misses'}
for r in csv.DictReader((p/'perf/status.csv').open()):
 b,rep,status=r['backend'],r['rep'],r['status']; f=p/'perf'/f'{b}-{rep}.csv'; values={}; running={}
 if status.startswith('exit_zero') and f.exists():
  for line in f.read_text().splitlines():
   parts=line.split(';')
   if len(parts)<5 or parts[2] not in required:continue
   try:values[parts[2]]=float(parts[0]);running[parts[2]]=float(parts[4].strip().rstrip('%'))
   except ValueError:pass
 if required<=values.keys() and all(running[k]>=99 for k in required) and values['cycles']>0 and values['cache-references']>0 and values['branches']>0:
  print(f'{b} rep={rep}: whole-process IPC={values["instructions"]/values["cycles"]:.3f}; cache miss %={100*values["cache-misses"]/values["cache-references"]:.3f}; branch miss %={100*values["branch-misses"]/values["branches"]:.3f}; raw counts in perf/')
 else: print(f'{b} rep={rep}: complete near-unmultiplexed hardware counters not established; see raw logs')
if (p/'perf/unavailable.txt').exists():print((p/'perf/unavailable.txt').read_text().strip())
for r in csv.DictReader((p/'bursts/status.csv').open()):
 f=p/'bursts'/r['rate']/'summary.json'; print(f'Loopback burst rate {r["rate"]}: {r["status"]}')
 if f.exists():
  x=json.loads(f.read_text());print(f'  verified {x["verified_replies"]}/{x["attempted_schedule"]}; scheduled latency us {x["scheduled_latency_us"]}; approx p99.99 tail observations {x["p99.99_tail_samples_approx"]}')
print('No physical NIC wire timestamps, physical core isolation, fixed frequency or bare-metal status asserted by this script. Incomplete runs are not latency success claims.')
