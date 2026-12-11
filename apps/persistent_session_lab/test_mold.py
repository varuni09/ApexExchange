#!/usr/bin/env python3
"""Independent UDP decoding, book reconstruction, gap repair and fenced publication."""
import argparse, hashlib, os, pathlib, random, socket, struct, subprocess, tempfile
from contextlib import ExitStack
from test_fenced import Cluster
from test_replica import no_reply, Node, same
from test_session import ack, cmd, enter, cancel, login, result, send, pack
from test_events import digest_book, export

SESSION=b'APEX000001'
def decode(packet):
    assert 20<=len(packet)<=1200
    session,seq,count=struct.unpack_from('!10sQH',packet);assert session==SESSION and seq>=1 and count!=65535
    pos=20;messages=[]
    for _ in range(count):
        assert pos+2<=len(packet);n=struct.unpack_from('!H',packet,pos)[0];pos+=2;assert pos+n<=len(packet)
        msg=packet[pos:pos+n];pos+=n;assert n=={b'A':36,b'E':31,b'X':23,b'D':19}[msg[:1]]
        assert msg[1:5]==b'\0\1\0\0';messages.append(msg)
    assert pos==len(packet)
    return seq,messages

def groups(raw):
    out=[];batch=[];pos=0
    while pos<len(raw):
        assert pos+2<=len(raw);n=struct.unpack_from('!H',raw,pos)[0];pos+=2;assert pos+n<=len(raw)
        b=raw[pos:pos+n];pos+=n;batch.append(b)
        if not decode(b)[1]:out.append(batch);batch=[]
    assert not batch;return out

def receive(s,with_source=False):
    batch=[]
    while True:
        b,source=s.recvfrom(2048);batch.append(b)
        if not decode(b)[1]:return (batch,source) if with_source else batch

def verify(batches,text):
    book={};next_seq=1;match=0;counts=dict(A=0,E=0,X=0,D=0);events=text.decode().splitlines()
    expected=[x.split() for x in events if x.startswith('B ')];trades={}
    for row in events:
        if row.startswith('T '):
            _,seq,_,buy,sell,px,q=row.split();trades.setdefault(int(seq),[]).append(tuple(map(int,(buy,sell,px,q))))
    assert len(batches)==len(expected)
    for command,(batch,(_,seq,size,digest)) in enumerate(zip(batches,expected),1):
        assert int(seq)==command;seen=[]
        for packet in batch:
            first,msgs=decode(packet);assert first==next_seq
            for m in msgs:
                next_seq+=1;kind=chr(m[0]);counts[kind]+=1;assert int.from_bytes(m[5:11],'big')==command
                oid=struct.unpack_from('!Q',m,11)[0]
                if kind=='A':
                    side=chr(m[19]);q=struct.unpack_from('!I',m,20)[0];px=struct.unpack_from('!I',m,32)[0];assert side in ('B','S') and m[24:32]==b'APEX    ' and q and px and oid not in book;book[oid]=(side,px,q)
                elif kind=='D':assert oid in book;del book[oid]
                else:
                    side,px,old=book[oid];q=struct.unpack_from('!I',m,19)[0];assert 0<q<=old
                    if kind=='E':
                        match+=1;assert struct.unpack_from('!Q',m,23)[0]==match;seen.append((oid,side,px,q))
                    else:assert q<old
                    if q==old:del book[oid]
                    else:book[oid]=(side,px,old-q)
        expected_trades=trades.get(command,[]);assert len(seen)==len(expected_trades)
        for (oid,side,px,q),(buy,sell,tpx,tq) in zip(seen,expected_trades):assert (oid,px,q)==(buy if side=='B' else sell,tpx,tq)
        assert len(book)==int(size) and digest_book(book)==int(digest),(command,book,digest)
    return counts,next_seq

def wire_export(exe,path):return subprocess.check_output([exe,str(path),'--mold'],timeout=30)

def run(binary,exporter,rounds,output):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        root=pathlib.Path(d);udp=st.enter_context(socket.socket(socket.AF_INET,socket.SOCK_DGRAM));udp.bind(('127.0.0.1',0));udp.settimeout(5)
        os.environ['APEX_MOLD_PORT']=str(udp.getsockname()[1]);st.callback(os.environ.pop,'APEX_MOLD_PORT',None)
        # Stall after the last trade is durable at both nodes, before any UDP send.
        hook=rounds+8;c=Cluster(st,binary,root,'--test-stop-after',str(hook));x,y=c.conn(st,1),c.conn(st,1);ack(login(x,1),1);ack(login(y,2),1)
        seq=[0,1,1];ref=[0,1,1];live=[];sources=[]
        def call(owner,payload,flags=0):
            s=x if owner==1 else y;req=cmd(seq[owner],payload,flags);r=send(s,req);seq[owner]+=1;batch,src=receive(udp,True);live.append(batch);sources.append(src);assert send(s,req)==r;return r
        def order(owner,buy,q,px,ioc=False):
            r=call(owner,enter(ref[owner],buy,q,px,ioc));ref[owner]+=1;return r
        result(order(1,False,8,1000),1,resting=8)
        result(order(2,True,3,1000,True),1,filled=3)
        result(call(1,cancel(1,4)),2,code=1,resting=1,cancelled=4)
        result(call(1,cancel(1,0)),3,code=1,cancelled=1)
        result(call(2,b'Z'),2,code=2)
        result(order(1,False,5,1000),4,resting=5)
        rng=random.Random(42)
        for _ in range(rounds):
            i=rng.randint(1,2);order(i,bool(rng.randrange(2)),rng.randint(1,12),rng.randint(1010,1020),True)
        result(order(1,False,7,900),seq[1]-1,resting=7)
        # IOC fill consumes the best-priced maker; exact lost reply recovered by retry.
        req=cmd(seq[2],enter(ref[2],True,7,900,True));no_reply(y,req);c.promote(hook)
        x,y=c.conn(st,2),c.conn(st,2);ack(login(x,1),seq[1]);ack(login(y,2),seq[2]+1);r=send(y,req);result(r,seq[2],filled=7);seq[2]+=1;ref[2]+=1
        # A retry must not publish the already committed feed event. A new order provides a gap watermark.
        order(2,True,4,800);assert len(live)==hook
        gap_start=decode(live[-2][-1])[0];gap_end=decode(live[-1][0])[0];assert gap_end>gap_start and sources[-1]!=sources[-2]
        udp.sendto(struct.pack('!10sQH',SESSION,gap_start,gap_end-gap_start),sources[-1]);recovered,source=udp.recvfrom(2048);assert source==sources[-1] and decode(recovered)[0]==gap_start and len(decode(recovered)[1])==gap_end-gap_start
        # A count-zero heartbeat does not consume a message sequence. Recreate this checkpoint marker for verification.
        repaired_batch=[recovered,struct.pack('!10sQH',SESSION,gap_end,0)]
        c.close();raw=wire_export(exporter,root/'standby');assert raw==wire_export(exporter,root/'standby')
        offline=groups(raw);assert len(offline)==hook+1
        assert live[:-1]==offline[:hook-1] and live[-1]==offline[-1]
        primary=groups(wire_export(exporter,root/'primary'));assert primary==offline[:hook]
        assert repaired_batch==offline[hook-1]
        repaired=live[:-1]+[repaired_batch]+live[-1:];counts,nxt=verify(repaired,export(exporter,root/'standby'));assert repaired==offline and all(counts.values())
        # An independently dropped first data packet is also detectable and repairable by sequence.
        assert decode(offline[0][-1])[0]>decode(offline[0][0])[0]
        if output:
            with open(output,'xb') as f:f.write(raw)
        print(f'PASS {len(offline)} commands; {nxt-1} ITCH messages {counts}; exact live/committed wire equality; independent FIFO book checks at every command')
        print(f'PASS fenced lost publication gap [{gap_start},{gap_end}); duplicate retry produced no datagram; live bounded retransmission; primary prefix and repeat SHA256={hashlib.sha256(raw).hexdigest()}')
def mixed(binary,exporter,rounds):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        root=pathlib.Path(d);udp=st.enter_context(socket.socket(socket.AF_INET,socket.SOCK_DGRAM));udp.bind(('127.0.0.1',0));udp.settimeout(5)
        env={'APEX_MOLD_PORT':str(udp.getsockname()[1])};b=Node(st,binary,root/'standby','standby',**env).ready();a=Node(st,binary,root/'primary','primary',b.port,**env).ready()
        sockets={i:a.conn(st) for i in range(1,5)};seq=[1]*5;refs=[1]*5;live=[]
        for i,s in sockets.items():ack(login(s,i),1)
        def call(i,payload,flags=0):
            req=cmd(seq[i],payload,flags);r=send(sockets[i],req);seq[i]+=1;live.append(receive(udp));assert send(sockets[i],req)==r;return r
        def order(i,buy,q,px,flags=0,ioc=False):
            r=call(i,enter(refs[i],buy,q,px,ioc),flags);refs[i]+=1;return r
        for i in (1,2):
            for _ in range(20):result(order(i,False,1,1000),seq[i]-1,resting=1)
        result(order(3,True,40,1000,ioc=True),1,filled=40);assert len(live[-1])==3 # 40 executions, split into two data packets and heartbeat
        rng=random.Random(2027)
        for _ in range(rounds):
            i=rng.randint(1,4);p=rng.randrange(10);q=rng.randrange(1,120);px=rng.randrange(995,1006)
            if p<6:order(i,bool(rng.randrange(2)),q,px,rng.choice([0,1,2,4,5,6]))
            elif p<8:call(i,cancel(rng.randrange(1,max(2,refs[i])),rng.randrange(0,15)))
            else:
                call(i,b'U'+pack('IIIQ',rng.randrange(1,max(2,refs[i])),refs[i],q,px)+b'0YN'+b' '*14+b'\0\0',rng.choice([0,1,2,4]));refs[i]+=1
        same(a,b);a.clean();b.clean();raw=wire_export(exporter,a.path);assert raw==wire_export(exporter,b.path);offline=groups(raw);assert live==offline
        counts,nxt=verify(live,export(exporter,a.path));assert all(counts.values()) if rounds>=1000 else counts['A'] and counts['E']
        print(f'PASS {len(live)} mixed-policy commands; {nxt-1} ITCH messages {counts}; 40-fill split datagram; primary/standby/live equality SHA256={hashlib.sha256(raw).hexdigest()}')
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('server');p.add_argument('exporter');p.add_argument('--rounds',type=int,default=1000);p.add_argument('--output');p.add_argument('--replica',required=True);a=p.parse_args();assert a.rounds>0;run(a.server,a.exporter,a.rounds,a.output);mixed(a.replica,a.exporter,a.rounds)
