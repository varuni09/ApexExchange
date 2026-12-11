#!/usr/bin/env python3
"""Independent wire fixtures and real TCP process checks; no third-party dependencies."""
import argparse, socket, struct, subprocess, select, time, random, tempfile, os
from contextlib import ExitStack

def pack(fmt,*a): return struct.pack('!'+fmt,*a)
def frame(b): return pack('H',len(b))+b
def exact(s,n):
    b=b''
    while len(b)<n:
        p=s.recv(n-len(b))
        if not p: raise EOFError('socket closed')
        b+=p
    return b
def recv(s): return exact(s,struct.unpack('!H',exact(s,2))[0])
def send(s,b): s.sendall(frame(b));return recv(s)
def login(s,a,token=None):return send(s,b'L'+pack('IQ',a,0x4150455800000000+a if token is None else token))
def enter(ref,buy,q,p, ioc=False):return b'O'+pack('I',ref)+(b'B' if buy else b'S')+pack('I',q)+b'APEX    '+pack('Q',p)+(b'3' if ioc else b'0')+b'YPNN'+b' '*14+b'\0\0'
def cancel(ref,total=0):return b'X'+pack('IIH',ref,total,0)
def cmd(seq,payload,flags=0):return b'C'+pack('QB',seq,flags)+payload
def result(b,seq,code=0,filled=0,resting=0,cancelled=0,trades=None):
    assert b[0:1]==b'R' and len(b)>=33,b
    a,c,oid,f,r,x,n=struct.unpack('!QHQIIIH',b[1:33]); assert (a,c,f,r,x)==(seq,code,filled,resting,cancelled),(a,c,oid,f,r,x,n)
    assert len(b)==33+28*n
    if trades is not None:assert [struct.unpack('!QQQI',b[33+i*28:61+i*28]) for i in range(n)]==trades
    return oid

def err(b,c,next_seq=0):assert b==b'E'+pack('BQ',c,next_seq),b
def ack(b,n):assert b==b'A'+pack('Q',n),b

def run(binary,rounds):
    with tempfile.TemporaryDirectory() as tmp, subprocess.Popen([binary,'0',os.path.join(tmp,'session.log')],stdout=subprocess.PIPE,stderr=None,text=True) as p:
        try:
            assert select.select([p.stdout],[],[],10)[0], 'server startup timeout'
            assert p.stdout.readline().strip()=='RECOVERED 0'
            line=p.stdout.readline();assert line.startswith('PORT '),line;port=int(line.split()[1]);
            with ExitStack() as st:
                def conn():
                    s=st.enter_context(socket.create_connection(('127.0.0.1',port),timeout=5));s.settimeout(5);return s
                a,b,bad=conn(),conn(),conn()
                err(send(bad,b'H'),3);err(login(bad,1,0),1)
                ack(login(a,1),1);ack(login(b,2),1);err(login(bad,1),2,1)
                assert send(a,b'H')==b'H'
                # TCP fragmentation: send every byte separately. Coalescing: multiple complete frames in one write.
                req=cmd(1,enter(1,False,5,1000));f=frame(req)
                for byte in f:a.sendall(bytes([byte]))
                r=recv(a);result(r,1,resting=5);assert send(a,req)==r
                err(send(a,cmd(1,enter(1,False,6,1000))),5,2)
                err(send(a,cmd(3,enter(3,False,1,1000))),6,2)
                b.sendall(frame(cmd(1,enter(1,True,3,1000,True)))+frame(b'H'))
                br=recv(b);result(br,1,filled=3,trades=[((2<<32)|1,(1<<32)|1,1000,3)]);assert recv(b)==b'H'
                # Retry a filled command must not generate another execution. Reconnect retains exact reply.
                b.close();b=conn()
                for _ in range(50):
                    response=login(b,2)
                    if response.startswith(b'A'):break
                    err(response,2,2);time.sleep(.01)
                ack(response,2);assert send(b,cmd(1,enter(1,True,3,1000,True)))==br
                result(send(a,cmd(2,cancel(1))),2,code=1,cancelled=2)
                err(send(a,req),6,3)
                err(send(a,cmd(3,enter(2,True,1,1000),3)),4,3)
                # A malformed OUCH payload consumes sequence, unlike malformed envelope/policy flags.
                malformed=cmd(3,b'Z');mr=send(a,malformed);result(mr,3,code=2);assert send(a,malformed)==mr
                # Disconnect after submission without reading acknowledgement; login reveals whether it executed.
                pending=cmd(4,enter(2,True,1,950));a.sendall(frame(pending));a.close();a=conn()
                for _ in range(50):
                    response=login(a,1)
                    if response.startswith(b'A'):break
                    assert response[0:2]==b'E\x02';time.sleep(.01)
                assert response in (b'A'+pack('Q',4),b'A'+pack('Q',5));result(send(a,pending),4,resting=1)
                result(send(a,cmd(5,cancel(2))),5,code=1,cancelled=1)
                bad.sendall(b'\xff\xff');assert bad.recv(1)==b''
                # Randomized quantities with independent expected maker, IOC and cancel accounting.
                rng=random.Random(42);sa,sb=6,2;ra,rb=3,2;total=0
                for _ in range(rounds):
                    q=rng.randint(1,20);take=rng.randint(1,q);px=rng.randint(900,1100)
                    x=cmd(sa,enter(ra,False,q,px));rx=send(a,x);result(rx,sa,resting=q);assert send(a,x)==rx;sa+=1
                    y=cmd(sb,enter(rb,True,take,px,True));ry=send(b,y);result(ry,sb,filled=take,trades=[((2<<32)|rb,(1<<32)|ra,px,take)]);assert send(b,y)==ry;sb+=1;rb+=1;total+=take
                    if q>take:result(send(a,cmd(sa,cancel(ra))),sa,code=1,cancelled=q-take);sa+=1
                    ra+=1
                print(f'TCP directed tests passed; {rounds} independent trade cycles; {total} shares executed; exact duplicate replies verified')
            p.terminate();out,_=p.communicate(timeout=10);assert p.returncode==0 and 'FINAL invariants=ok' in out,(p.returncode,out);print(out.strip())
        finally:
            if p.poll() is None:p.kill();p.wait()
if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('binary');parser.add_argument('--rounds',type=int,default=1000);a=parser.parse_args();run(a.binary,a.rounds)
