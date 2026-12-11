#!/usr/bin/env python3
"""Verify archived manifests and regenerate release metrics, not synthetic estimates."""
import csv, hashlib, io, json, math, re, statistics
from pathlib import Path
from zipfile import ZipFile
ROOT=Path(__file__).resolve().parents[1]
E=ROOT/'docs/release/evidence'
def require(ok,msg):
    if not ok: raise ValueError(msg)
def sha(b): return hashlib.sha256(b).hexdigest()
def read(z,n): return z.read(n).decode()
def rows(z,n): return list(csv.DictReader(io.StringIO(read(z,n))))
def verify(z):
    require(len(z.namelist())==len(set(z.namelist())), 'duplicate archive entries')
    seen=set()
    for line in read(z,'SHA256SUMS').splitlines():
        digest,name=line.split(maxsplit=1); name=name.lstrip('*').removeprefix('./')
        require(name not in seen and sha(z.read(name))==digest, 'manifest mismatch: '+name)
        seen.add(name)
    return len(seen)
def med(z,n):
    r=rows(z,n); out={b:statistics.median(float(x['events_per_second']) for x in r if x['backend']==b) for b in ('native','flat')}
    require(len(r)==6 and all(sum(x['backend']==b for x in r)==3 for b in out),'unexpected run count')
    return out
print('# Release evidence (archived runs)\n')
for n in ('protocol','engine','historical','adversarial','hardware'):
    with ZipFile(E/(n+'.zip')) as z: print(f'- {n}: {verify(z)} manifest entries verified')
with ZipFile(E/'historical.zip') as h, ZipFile(E/'hardware.zip') as p:
    m=json.loads(read(h,'trace-meta.json')); require(m==json.loads(read(p,'trace-meta.json')),'trace metadata mismatch')
    require(read(h,'replay-hashes.txt')==read(p,'replay-hashes.txt'),'replay manifest mismatch')
    hashes=[s.split()[0] for s in read(h,'replay-hashes.txt').splitlines()[:5]]; require(len(hashes)==5 and len(set(hashes))==1,'replay hash mismatch')
    print(f"\nHistorical messages scanned: {m['raw_messages']:,}; {m['symbol']} events: {m['selected_events']:,}.\n\nReplay checkpoint SHA-256: `{hashes[0]}`. (Original trace/checkpoint files not bundled.)")
    print('\n| Timed passive book maintenance | Native events/s | Flat events/s | Flat slower |\n|---|---:|---:|---:|')
    for label,z,f in [('Original',h,'bench.csv'),('Pinned',p,'pinned.csv')]:
        a=med(z,f); print(f"| {label} | {a['native']:,.0f} | {a['flat']:,.0f} | {100*(1-a['flat']/a['native']):.2f}% |")
    print('\nWSL2; pinned logical CPUs, not isolated physical cores. Hardware counters unavailable.\n')
    print('| Offered commands/s | Verified | P50 (s) | P99 (s) | P99.9 (s) | P99.99 (s) | Max (s) |\n|---:|---:|---:|---:|---:|---:|---:|')
    for rate in (1000,4000):
        r=rows(p,f'bursts/{rate}/latency.csv'); s=json.loads(read(p,f'bursts/{rate}/summary.json'))
        require(s['complete_run'] and len(r)==s['attempted_schedule']==s['verified_replies']==20000,'incomplete burst')
        require(all(x['status']=='verified_reply' and int(x['sequence'])==i for i,x in enumerate(r,1)),'bad burst accounting')
        v=sorted(int(x['reply_ns_relative'])-int(x['scheduled_ns_relative']) for x in r)
        qs=[v[math.ceil(q*len(v))-1] for q in (.5,.99,.999,.9999,1)]
        require(all(abs(n/1000-s['scheduled_latency_us'][k])<.001 for n,k in zip(qs,('p50','p99','p99.9','p99.99','max'))),'quantile mismatch')
        print(f'| {rate:,} | {len(v):,} | '+' | '.join(f'{n/1e9:.2f}' for n in qs)+' |')
    print('\nScheduled application-loopback latency, single synchronous committed server, no replica. P99.99 has only about two tail observations per run. Not physical wire latency.')
with ZipFile(E/'engine.zip') as z:
    print('\n| Differential commands | Release | ASan/UBSan |\n|---|---:|---:|')
    totals=[]
    for prefix in ('release','sanitized'):
        lines=read(z,prefix+'-flat-differential.log').splitlines(); a=sum(int(re.search(r'commands=(\d+)',x)[1]) for x in lines if x.startswith('seed=')); b=sum(int(re.search(r'commands=(\d+)',x)[1]) for x in lines if x.startswith('native-core seed=')); require(a and b and all('exact=pass' in x and 'observed_cpp_allocations=0' in x for x in lines if x.startswith('native-core seed=')),'core audit failed'); totals.append((a,b))
    print(f'| Shared-gateway policies | {totals[0][0]:,} | {totals[1][0]:,} |\n| Direct core operations (candidate allocation audit) | {totals[0][1]:,} | {totals[1][1]:,} |')
with ZipFile(E/'protocol.zip') as z:
    print('\nProtocol transcripts (SHA-256 of bundled Release bytes):\n')
    for name in ('release-events.txt','release-mold.bin','release-ouch-output.bin'):
        digest=sha(z.read(name)); log={'release-events.txt':'release-events.log','release-mold.bin':'release-mold.log','release-ouch-output.bin':'release-ouch-output.log'}[name]; require(digest in read(z,log),'protocol hash mismatch'); print(f'- {name}: `{digest}`')
print('\nFor fault, fuzzing and failover logs see the archived ZIPs. Checksums establish archive consistency, not independent provenance or formal correctness.')
