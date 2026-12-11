#!/usr/bin/env python3
"""Strict selected-symbol visible-order trace from length-prefixed ITCH 5.0."""
import argparse, collections, gzip, hashlib, json, pathlib, struct

LENGTHS={b'A':36,b'F':40,b'E':31,b'C':36,b'X':23,b'D':19,b'U':35,b'R':39,b'S':12}
def num(b,o,n): return int.from_bytes(b[o:o+n],'big')
def normalize(source, symbol, out, interval):
    counts=collections.Counter(); live={}; peak=[0,0]; sizes=[0,0]; locate=None; events=0; total=0; saw_start=False; saw_end=False
    digest=hashlib.sha256()
    def checkpoint(f):
        f.write(f'@ {events}\n')
        for oid,(side,px,q) in sorted(live.items(),key=lambda kv:(kv[1][0]!='B',-kv[1][1] if kv[1][0]=='B' else kv[1][1])):
            f.write(f'{oid} {side} {px} {q}\n')
    def remove(oid):
        side,px,q=live.pop(oid); sizes[side=='S']-=1; return side,px,q
    def add(oid,side,px,q):
        if not oid or oid in live or side not in ('B','S') or not px or not q: raise ValueError('invalid add or replacement')
        live[oid]=(side,px,q); i=side=='S'; sizes[i]+=1; peak[i]=max(peak[i],sizes[i])
    opn=gzip.open if str(source).endswith('.gz') else open
    with opn(source,'rb') as f, (out/'trace.txt').open('w') as trace, (out/'oracle.txt').open('w') as oracle:
        while True:
            h=f.read(2)
            if not h: break
            if len(h)!=2: raise ValueError('truncated length')
            n=num(h,0,2); b=f.read(n)
            if not n or len(b)!=n or n<11: raise ValueError('truncated/short record')
            digest.update(h); digest.update(b); total+=1; t=b[:1]
            if t in LENGTHS and n!=LENGTHS[t]: raise ValueError(f'wrong length {t!r}: {n}')
            loc=num(b,1,2)
            if t==b'S':
                saw_start |= b[11:12]==b'O'; saw_end |= b[11:12]==b'C'
            if t==b'R' and b[11:19].decode('ascii').strip()==symbol:
                if locate is not None and locate!=loc: raise ValueError('symbol locate changed')
                locate=loc
            if t not in (b'A',b'F',b'E',b'C',b'X',b'D',b'U') or loc!=locate: continue
            oid=num(b,11,8); new=0
            if t in (b'A',b'F'):
                if b[24:32].decode('ascii').strip()!=symbol: raise ValueError('symbol mismatch')
                side=chr(b[19]); q=num(b,20,4); px=num(b,32,4); add(oid,side,px,q); op='A'
            else:
                if oid not in live: raise ValueError(f'unknown selected-symbol reference {oid} at record {total}')
                side,px,old=live[oid]
                if t==b'U':
                    new=num(b,19,8); q=num(b,27,4); px=num(b,31,4); remove(oid); add(new,side,px,q); op='U'
                elif t==b'D':
                    q=0; remove(oid); op='D'
                else:
                    delta=num(b,19,4)
                    if not 0<delta<=old: raise ValueError('invalid reduction')
                    q=old-delta; op='R'
                    if q: live[oid]=(side,px,q)
                    else: remove(oid)
            line=f'{op} {oid} {new} {side} {px} {q}\n'; trace.write(line); oracle.write('! '+line); counts[t.decode()]+=1; events+=1
            if events%interval==0: checkpoint(oracle)
        if not events or locate is None: raise ValueError('no selected symbol events')
        if not saw_start or not saw_end: raise ValueError('not a complete ITCH system-event day (O/C missing)')
        if events%interval: checkpoint(oracle)
    meta={'source':str(source),'symbol':symbol,'stock_locate':locate,'raw_uncompressed_sha256':digest.hexdigest(),'raw_messages':total,'selected_events':events,'counts':dict(sorted(counts.items())),'peak_buy':peak[0],'peak_sell':peak[1],'final_open':len(live),'checkpoint_interval':interval,'start_end_markers':True}
    (out/'trace-meta.json').write_text(json.dumps(meta,indent=2)+'\n'); print(json.dumps(meta))
if __name__=='__main__':
    p=argparse.ArgumentParser(); p.add_argument('source',type=pathlib.Path); p.add_argument('symbol'); p.add_argument('out',type=pathlib.Path); p.add_argument('--interval',type=int,default=100000); a=p.parse_args();
    if a.interval<=0: p.error('interval must be positive')
    a.out.mkdir(parents=True,exist_ok=True); normalize(a.source,a.symbol,a.out,a.interval)
