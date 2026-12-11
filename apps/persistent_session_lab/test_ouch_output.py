#!/usr/bin/env python3
"""Independent byte fixtures for OUCH-style reports and read-only Soup drop copy."""
import argparse, hashlib, pathlib, tempfile
from contextlib import ExitStack
from test_session import pack, frame, send, enter, cancel, login
from test_soup import read_data
from test_fenced import Cluster, same
from test_replica import Node

SID=b'APEXOUCH01'; DC=b'APEXDROP01'
def lp(owner,seq,session=None):
    return b'L'+(f'OUCH0{owner}'.encode() if owner else b'APEXDC')+b'LABPASS001'+(session if session else SID if owner else DC)+f'{seq:20d}'.encode()
def connect(s,owner,seq):
    assert send(s,lp(owner,seq))==b'A'+(SID if owner else DC)+f'{seq:20d}'.encode();return s
def head(t,k,ref):return t+pack('QI',k,ref)
def accepted(k,owner,ref,buy,q,px,ioc=False,old=None):
    h=head(b'A' if old is None else b'U',k,ref if old is None else old)
    if old is not None:h+=pack('I',ref)
    return h+(b'B' if buy else b'S')+pack('I',q)+b'APEX    '+pack('Q',px)+(b'3' if ioc else b'0')+b'Y'+pack('Q',(owner<<32)|ref)+b'PNNL'+b' '*14+b'\0\0'
def exe(k,ref,q,px,flag,match):return head(b'E',k,ref)+pack('IQ',q,px)+flag+pack('QH',match,0)
def cancelled(k,ref,q,reason):return head(b'C',k,ref)+pack('I',q)+reason+b'\0\0'
def reject(k,ref,code):return head(b'J',k,ref)+pack('H',0x8000+code)+b' '*14+b'\0\0'
def replace(old,new,q,px):return b'U'+pack('IIIQ',old,new,q,px)+b'0YN'+b' '*14+b'\0\0'
def run(binary,replica,rounds,output):
    with tempfile.TemporaryDirectory() as tmp,ExitStack() as st:
        root=pathlib.Path(tmp);hook=11+2*rounds;c=Cluster(st,binary,root,'--test-stop-after',str(hook));s={i:connect(c.conn(st,1),i,1) for i in (0,1,2)}
        bad=c.conn(st,1);assert send(bad,lp(1,1))==b'JA'
        bad=c.conn(st,1);assert send(bad,lp(2,1,b'APEX000001'))==b'JS'
        bad=c.conn(st,1);assert login(bad,1)[:2]==b'E\x02'
        bad=connect(c.conn(st,1),0,1);bad.sendall(frame(b'U'+enter(99,True,1,1000)));assert bad.recv(1)==b''
        hist={0:[],1:[],2:[]};n=0
        def remember(events):
            for owner,b in events:hist[owner].append(b);hist[0].append(pack('I',owner)+b)
        def verify(events):
            for owner,b in events:
                got=read_data(s[owner]);assert got==b,(got.hex(),b.hex());assert read_data(s[0])==pack('I',owner)+b
            remember(events)
        def call(owner,payload,events):
            nonlocal n;n+=1;s[owner].sendall(frame(b'U'+payload));verify(events)
        call(1,enter(1,False,8,1000),[(1,accepted(1,1,1,False,8,1000))])
        call(2,enter(1,True,3,1000,True),[(2,accepted(2,2,1,True,3,1000,True)),(2,exe(2,1,3,1000,b'R',1)),(1,exe(2,1,3,1000,b'A',1))])
        call(1,replace(1,2,6,1000),[(1,accepted(3,1,2,False,3,1000,old=1))])
        call(1,cancel(2,4),[(1,cancelled(4,2,2,b'U'))])
        call(1,cancel(2),[(1,cancelled(5,2,1,b'U'))])
        call(1,enter(2,False,1,1000),[(1,reject(6,2,4))])
        call(2,cancel(99),[(2,head(b'I',7,99)+b'\0\0')])
        call(2,enter(2,True,5,900,True),[(2,accepted(8,2,2,True,5,900,True)),(2,cancelled(8,2,5,b'T'))])
        call(1,b'Z',[(1,reject(9,0,2))])
        for i in range(rounds):
            ref=10+i;k=n+1;call(1,enter(ref,False,2,1000),[(1,accepted(k,1,ref,False,2,1000))]);k=n+1
            call(2,enter(ref,True,2,1000,True),[(2,accepted(k,2,ref,True,2,1000,True)),(2,exe(k,ref,2,1000,b'R',i+2)),(1,exe(k,ref,2,1000,b'A',i+2))])
        ref=rounds+20;k=n+1;call(1,enter(ref,False,7,1000),[(1,accepted(k,1,ref,False,7,1000))]);k=n+1;assert k==hook
        same(root);s[2].sendall(frame(b'U'+enter(ref,True,7,1000,True)))
        try:read_data(s[2])
        except (EOFError,ConnectionResetError):pass
        else:raise AssertionError('unexpected report before fencing')
        c.promote(hook);saved=(root/'standby').read_bytes();before={i:len(h)+1 for i,h in hist.items()}
        s={i:connect(c.conn(st,2),i,before[i]) for i in (0,1,2)}
        verify([(2,accepted(k,2,ref,True,7,1000,True)),(2,exe(k,ref,7,1000,b'R',rounds+2)),(1,exe(k,ref,7,1000,b'A',rounds+2))])
        assert (root/'standby').read_bytes()==saved
        # Recover without trading: same 256-message tails after complete process restart.
        c.close();node=Node(st,replica,root/'standby','standby').ready(hook);node.promote(hook)
        for i,h in hist.items():
            first=max(1,len(h)-255);q=connect(node.conn(st),i,first)
            assert [read_data(q) for _ in h[first-1:]]==h[first-1:]
            q.sendall(frame(b'O'));assert q.recv(1)==b''
            if first>1:
                bad=node.conn(st);assert send(bad,lp(i,first-1))==b'JS'
        assert (root/'standby').read_bytes()==saved;node.clean()
        raw=b''.join(frame(b) for b in hist[0]);digest=hashlib.sha256(raw).hexdigest()
        if output:pathlib.Path(output).write_bytes(raw)
        print(f'PASS {hook} commands; {len(hist[0])} drop-copy reports; {rounds+2} paired fills; A/U/C/E/J/I exact fixtures; fenced lost-report recovery and restart tails; ownership; read-only drop copy; SHA256={digest}')
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('--replica',required=True);p.add_argument('--rounds',type=int,default=1000);p.add_argument('--output');a=p.parse_args();assert a.rounds>0;run(a.binary,a.replica,a.rounds,a.output)
