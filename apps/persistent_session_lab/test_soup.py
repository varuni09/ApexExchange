#!/usr/bin/env python3
"""Independent SoupBinTCP 4.0 framing fixtures with real TCP and fenced failover."""
import argparse, os, pathlib, signal, tempfile, time
from contextlib import ExitStack
from test_session import frame, recv, send, enter, cancel, result, login, cmd, ack
from test_fenced import Cluster, same
from test_replica import Node
from test_session import pack

def login_packet(owner, seq=1, session=b' '*10, password=b'LABPASS001'):
    return b'L'+f'APEX0{owner}'.encode()+password+session+f'{seq:20d}'.encode()
def accept(seq):return b'AAPEX000001'+f'{seq:20d}'.encode()
def read_data(s):
    while True:
        b=recv(s)
        if b==b'H':continue
        assert b[:1]==b'S',b
        return b[1:]
def order(s,p):s.sendall(frame(b'U'+p));return read_data(s)
def open_soup(c,st,node,owner,seq=1):
    s=c.conn(st,node);assert send(s,login_packet(owner,seq))==accept(seq);return s

def rejects(c,st,node,body,reason):
    s=c.conn(st,node);assert send(s,body)==b'J'+reason;assert s.recv(1)==b''

def run(binary,rounds):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        root=pathlib.Path(d);c=Cluster(st,binary,root)
        rejects(c,st,1,login_packet(1,password=b'WRONG00000'),b'A')
        rejects(c,st,1,login_packet(1,session=b'WRONG00000'),b'S')
        rejects(c,st,1,login_packet(1,2),b'S')
        rejects(c,st,1,login_packet(1)[:-20]+b'9'*20,b'S')
        x=c.conn(st,1);p=frame(login_packet(1));
        for b in p:x.sendall(bytes([b]))
        assert recv(x)==accept(1)
        y=open_soup(c,st,1,2)
        rejects(c,st,1,login_packet(1),b'A')
        # Existing custom protocol cannot take the same account while Soup owns it.
        other=c.conn(st,1);assert login(other,1)[:2]==b'E\x02'
        assert recv(x)==b'H';x.sendall(frame(b'R'))
        # Two coalesced U frames: one order and a malformed business payload.
        x.sendall(frame(b'U'+enter(1,False,5,1000))+frame(b'U?'))
        r1=read_data(x);result(r1,1,resting=5);r2=read_data(x);result(r2,2,code=2)
        r=order(y,enter(1,True,5,1000,True));result(r,1,filled=5,trades=[((2<<32)|1,(1<<32)|1,1000,5)])
        # Logout drains before closing, then replay multiple exact replies without new commands.
        x.sendall(frame(b'O'));assert x.recv(1)==b''
        x=open_soup(c,st,1,1,1);assert read_data(x)==r1 and read_data(x)==r2
        count=3;sx=3;sy=2;last=[]
        for i in range(2,rounds+2):
            a=order(x,enter(i,False,2,1000));result(a,sx,resting=2);sx+=1;count+=1
            b=order(y,enter(i,True,2,1000,True));result(b,sy,filled=2,trades=[((2<<32)|i,(1<<32)|i,1000,2)]);last.append(b);sy+=1;count+=1
        same(root);os.kill(c.nodes[1][0],signal.SIGKILL);c.promote(count)
        before=(root/'standby').read_bytes()
        # Recover exact previous sequenced output after automatic fenced promotion.
        y=open_soup(c,st,2,2,sy-1);assert read_data(y)==last[-1]
        assert (root/'standby').read_bytes()==before
        y.sendall(frame(b'O'));assert y.recv(1)==b''
        if rounds>=65:rejects(c,st,2,login_packet(2,1),b'S')
        z=c.conn(st,2);assert send(z,login_packet(2,0))==accept(sy-1);assert read_data(z)==last[-1];z.sendall(frame(b'O'));assert z.recv(1)==b''
        x=open_soup(c,st,2,1,sx);y=open_soup(c,st,2,2,sy)
        a=order(x,enter(rounds+2,False,3,1000));result(a,sx,resting=3)
        b=order(y,enter(rounds+2,True,3,1000,True));result(b,sy,filled=3,trades=[((2<<32)|(rounds+2),(1<<32)|(rounds+2),1000,3)])
        # Native cancel/replace path over the same transport, preserving ownership.
        result(order(x,enter(rounds+3,False,8,1200)),sx+1,resting=8)
        replace=b'U'+pack('IIIQ',rounds+3,rounds+4,6,1200)+b'0YN'+b' '*14+b'\0\0'
        result(order(x,replace),sx+2,resting=6)
        result(order(y,cancel(rounds+4)),sy+1,code=5)
        result(order(x,cancel(rounds+4)),sx+3,code=1,cancelled=6)
        print(f'PASS {rounds} replicated Soup trade cycles; {count} acknowledged commands before fenced failover; exact replay without append, ownership, fragmentation, coalescing, heartbeat, logout, login rejection and continued trading')
def lost_reply(binary):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        root=pathlib.Path(d);c=Cluster(st,binary,root,'--test-stop-after','2')
        x=open_soup(c,st,1,1);y=open_soup(c,st,1,2)
        result(order(x,enter(1,False,5,1000)),1,resting=5)
        y.sendall(frame(b'U'+enter(1,True,5,1000,True)))
        try:read_data(y)
        except (EOFError,ConnectionResetError):pass
        else:raise AssertionError('unexpected reply before fencing')
        c.promote(2);before=(root/'standby').read_bytes();z=open_soup(c,st,2,2,1)
        result(read_data(z),1,filled=5,trades=[((2<<32)|1,(1<<32)|1,1000,5)])
        assert (root/'standby').read_bytes()==before
        print('PASS lost Soup response after replica commit recovered through fenced promotion without re-submission')

def restart(binary):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        path=pathlib.Path(d)/'journal';a=Node(st,binary,path,'standby').ready();a.promote(0)
        x=a.conn(st);assert send(x,login_packet(1))==accept(1)
        one=order(x,enter(1,False,5,1000));two=order(x,cancel(1));a.clean();before=path.read_bytes()
        b=Node(st,binary,path,'standby').ready(2);b.promote(2);x=b.conn(st)
        assert send(x,login_packet(1))==accept(1);assert read_data(x)==one and read_data(x)==two
        assert path.read_bytes()==before;b.clean()
        print('PASS full process restart rebuilt Soup replay cache from durable journal')

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('--replica',required=True);p.add_argument('--rounds',type=int,default=100);a=p.parse_args();assert a.rounds>0;run(a.binary,a.rounds);lost_reply(a.binary);restart(a.replica)
