#!/usr/bin/env python3
"""Independent subscriber from event rows; exact replies from real TCP; replica equality."""
import argparse, hashlib, pathlib, random, struct, subprocess, tempfile, zlib
from contextlib import ExitStack
from test_replica import pair, same
from test_session import ack, login, send, cmd, enter, cancel, pack, result, frame

def digest_book(book):
    h=14695981039346656037
    # Python dict insertion order encodes FIFO; stable sort orders price levels.
    for oid,(side,px,q) in sorted(book.items(),key=lambda item:(item[1][0]!='B',-item[1][1] if item[1][0]=='B' else item[1][1])):
        for b in f'{oid} {side} {px} {q}\n'.encode():h=((h^b)*1099511628211)&((1<<64)-1)
    return h

def verify(data,expected):
    lines=iter(data.decode().splitlines());assert next(lines)=='APEX-EVENTS 1';book={};seq=0;trades=rejects=0
    for owner,reply in expected:
        seq+=1;assert next(lines)==f'R {seq} {owner} {frame(reply).hex()}'
        _,code,_,_,_,_,n=struct.unpack('!QHQIIIH',reply[1:33]);assert len(reply)==33+28*n
        if code>1:rejects+=1;assert n==0
        for i in range(1,n+1):
            buy,sell,px,q=struct.unpack_from('!QQQI',reply,33+28*(i-1));assert next(lines)==f'T {seq} {i} {buy} {sell} {px} {q}'
            for oid,side in [(buy,'B'),(sell,'S')]:assert next(lines)==f'D {seq} {i} {oid>>32} {oid} {side} {px} {q}'
            trades+=1
        line=next(lines)
        while line.startswith('M '):
            assert code<=1;_,s,op,oid,side,px,q=line.split();assert int(s)==seq;oid,px,q=map(int,(oid,px,q));assert q>0 and side in ('B','S')
            if op=='A':assert oid not in book;book[oid]=(side,px,q)
            elif op=='X':assert book.pop(oid)==(side,px,q)
            elif op=='Q':assert book[oid][:2]==(side,px) and book[oid][2]>q;book[oid]=(side,px,q)
            else:raise AssertionError(op)
            line=next(lines)
        assert line==f'B {seq} {len(book)} {digest_book(book)}',line
    assert next(lines)==f'END {seq}' and next(lines,None) is None
    return trades,rejects,book

def export(binary,path,ok=True):
    p=subprocess.run([binary,str(path)],capture_output=True,timeout=30)
    assert (p.returncode==0)==ok,(p.returncode,p.stderr)
    if not ok:assert not p.stdout.splitlines()[-1:] or not p.stdout.splitlines()[-1].startswith(b'END ')
    return p.stdout

def run(server,exporter,rounds,output=None):
    with tempfile.TemporaryDirectory() as tmp, ExitStack() as st:
        root=pathlib.Path(tmp);a,b=pair(st,server,root);sockets={i:a.conn(st) for i in range(1,5)};seq=[1]*5;refs=[1]*5;expected=[]
        for i,s in sockets.items():ack(login(s,i),1)
        def call(owner,payload,flags=0):
            s=sockets[owner];req=cmd(seq[owner],payload,flags);reply=send(s,req);assert send(s,req)==reply;expected.append((owner,reply));seq[owner]+=1;return reply
        def order(owner,buy,q,px,flags=0,ioc=False):
            r=call(owner,enter(refs[owner],buy,q,px,ioc),flags);refs[owner]+=1;return r
        result(order(1,False,8,1000),1,resting=8);result(order(1,False,5,1000),2,resting=5)
        result(order(2,True,3,1000,ioc=True),1,filled=3,trades=[((2<<32)|1,(1<<32)|1,1000,3)])
        result(call(1,cancel(1,6)),3,code=1,resting=3,cancelled=2)
        result(order(2,True,5,1000,1),2,filled=5,trades=[((2<<32)|2,(1<<32)|1,1000,3),((2<<32)|2,(1<<32)|2,1000,2)])
        result(order(2,True,1,1000,2),3,code=13)
        result(order(1,True,1,1000,4),4,code=15)
        result(call(3,b'Z'),1,code=2)
        result(call(1,b'U'+pack('IIIQ',2,refs[1],4,1001)+b'0YN'+b' '*14+b'\0\0'),5,resting=2);refs[1]+=1
        rng=random.Random(2027)
        for _ in range(rounds):
            i=rng.randint(1,4);p=rng.randrange(10);q=rng.randrange(1,120);px=rng.randrange(995,1006)
            if p<6:order(i,bool(rng.randrange(2)),q,px,rng.choice([0,1,2,4,5,6]))
            elif p<8:call(i,cancel(rng.randrange(1,max(2,refs[i])),rng.randrange(0,15)))
            else:
                call(i,b'U'+pack('IIIQ',rng.randrange(1,max(2,refs[i])),refs[i],q,px)+b'0YN'+b' '*14+b'\0\0',rng.choice([0,1,2,4]));refs[i]+=1
        same(a,b);export(exporter,a.path,False) # cannot inspect running writer
        a.clean();b.clean();raw=a.path.read_bytes();mark=pathlib.Path(str(a.path)+'.commit');before=mark.read_bytes()
        data=export(exporter,a.path);assert data==export(exporter,a.path)==export(exporter,b.path)
        trades,rejects,book=verify(data,expected);assert trades>=3 and rejects>=3;assert raw==a.path.read_bytes() and before==mark.read_bytes()
        bad=root/'bad';badmark=pathlib.Path(str(bad)+'.commit');badmark.write_bytes(before)
        bad.write_bytes(raw+b'ignored local uncommitted suffix');assert export(exporter,bad)==data
        bad.write_bytes(raw[:-1]);export(exporter,bad,False)
        corrupt=bytearray(raw);length=struct.unpack_from('!I',corrupt,13)[0];pos=21+length;length=struct.unpack_from('!I',corrupt,pos+13)[0];end=pos+17+length;corrupt[end-1]^=1;struct.pack_into('!I',corrupt,end,zlib.crc32(corrupt[pos:end]));bad.write_bytes(corrupt);export(exporter,bad,False)
        bad.write_bytes(raw);badmark.unlink();export(exporter,bad,False)
        if output is not None:
            with open(output,'xb') as f:f.write(data)
        print(f'PASS {len(expected)} sequenced commands; {trades} trades; {rejects} business rejects; {len(book)} final resting orders; exact replies, both trade legs and subscriber reconstruction at every sequence')
        print(f'PASS identical primary/standby/repeated exports SHA256={hashlib.sha256(data).hexdigest()}; read-only, live writer refused, uncommitted suffix excluded, truncation and valid-CRC wrong reply refused, missing watermark refused')
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('server');p.add_argument('exporter');p.add_argument('--rounds',type=int,default=1000);p.add_argument('--output');a=p.parse_args();run(a.server,a.exporter,a.rounds,a.output)
