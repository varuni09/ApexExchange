#!/usr/bin/env python3
"""Real process/TCP tests, independent expected trade tuples and reply byte checks."""
import argparse, os, pathlib, random, signal, socket, subprocess, tempfile, select
from contextlib import ExitStack
from test_session import pack, frame, recv, send, login, enter, cancel, cmd, result, ack

class Node:
    def __init__(self, stack, binary, path, role, port=None, **hooks):
        env={k:v for k,v in os.environ.items() if not k.startswith('APEX_')}
        env.update(APEX_REPLICA_ROLE=role, **hooks)
        if port is not None: env['APEX_REPLICA_PORT']=str(port)
        self.path=path
        self.p=subprocess.Popen([binary,'0',str(path)],env=env,stdout=subprocess.PIPE,stderr=None,text=True,bufsize=1)
        stack.callback(self.close)
    def ready(self, count=0):
        # Buffered readline may already hold PORT, so only select on first line.
        assert select.select([self.p.stdout],[],[],15)[0], 'startup timeout'
        assert self.p.stdout.readline().strip()==f'RECOVERED {count}'
        line=self.p.stdout.readline().strip();assert line.startswith('PORT '),line
        self.port=int(line.split()[1]);return self
    def conn(self, stack):
        s=stack.enter_context(socket.create_connection(('127.0.0.1',self.port),timeout=5));s.settimeout(5);return s
    def kill(self):
        self.p.kill();assert self.p.wait(timeout=10)==-signal.SIGKILL
    def promote(self, count):
        self.p.send_signal(signal.SIGUSR1)
        assert select.select([self.p.stdout],[],[],10)[0], 'promotion timeout'
        assert self.p.stdout.readline().strip()==f'PROMOTED {count}'
    def close(self):
        if self.p.poll() is None:
            self.p.terminate()
            try:self.p.wait(timeout=5)
            except subprocess.TimeoutExpired:self.p.kill();self.p.wait()
        self.p.stdout.close()
    def clean(self):
        self.p.terminate();out,_=self.p.communicate(timeout=10);assert self.p.returncode==0 and 'FINAL invariants=ok' in out,(self.p.returncode,out)

def pair(stack,binary,root,**hooks):
    b=Node(stack,binary,root/'standby','standby').ready()
    a=Node(stack,binary,root/'primary','primary',b.port,**hooks).ready()
    return a,b

def same(a,b):
    assert a.path.read_bytes()==b.path.read_bytes()
    assert pathlib.Path(str(a.path)+'.commit').read_bytes()==pathlib.Path(str(b.path)+'.commit').read_bytes()

def no_reply(s,request):
    try: send(s,request)
    except (EOFError,ConnectionResetError,BrokenPipeError):return
    raise AssertionError('unexpected acknowledgement')

def load_failover(binary,rounds):
    rng=random.Random(42)
    with tempfile.TemporaryDirectory() as d, ExitStack() as st:
        root=pathlib.Path(d);a,b=pair(st,binary,root)
        bad=b.conn(st);no_reply(bad,b'L'+pack('IQ',1,0x4150455800000001))
        x,y=a.conn(st),a.conn(st);ack(login(x,1),1);ack(login(y,2),1)
        sx=sy=1;count=0;shares=0
        for i in range(1,rounds+1):
            q=rng.randint(1,20);px=rng.randint(900,1100)
            req=cmd(sx,enter(i,False,q,px));r=send(x,req);result(r,sx,resting=q);assert send(x,req)==r;sx+=1;count+=1
            req=cmd(sy,enter(i,True,q,px,True));r=send(y,req);result(r,sy,filled=q,trades=[((2<<32)|i,(1<<32)|i,px,q)]);assert send(y,req)==r;sy+=1;count+=1;shares+=q
        # A business rejection is sequenced and replicated too.
        reject=cmd(sx,b'Z');rr=send(x,reject);result(rr,sx,code=2);sx+=1;count+=1
        # Resting order survives promotion, then executes once on the promoted standby.
        req=cmd(sx,enter(rounds+1,False,7,1000));rx=send(x,req);result(rx,sx,resting=7);sx+=1;count+=1
        same(a,b);a.kill();b.promote(count)
        x,y=b.conn(st),b.conn(st);ack(login(x,1),sx);ack(login(y,2),sy)
        assert send(x,req)==rx
        trade=cmd(sy,enter(rounds+1,True,7,1000,True));ry=send(y,trade);result(ry,sy,filled=7,trades=[((2<<32)|(rounds+1),(1<<32)|(rounds+1),1000,7)]);assert send(y,trade)==ry
        b.clean()
        # Restart in standby role, promote again; same latest response, no new log bytes.
        old=b.path.read_bytes();c=Node(st,binary,b.path,'standby').ready(count+1);c.promote(count+1);z=c.conn(st);ack(login(z,2),sy+1);assert send(z,trade)==ry;assert c.path.read_bytes()==old;c.clean()
        print(f'PASS {rounds} replicated trade cycles, {shares} shares, {count} identical pre-failover journal pairs; business reject, warm promotion, recovered latest reply and no duplicate append')

def boundary(binary,hook,replicated,pre_rounds=0):
    with tempfile.TemporaryDirectory() as d, ExitStack() as st:
        a,b=pair(st,binary,pathlib.Path(d),**{hook:str(2*pre_rounds+2)})
        x,y=a.conn(st),a.conn(st);ack(login(x,1),1);ack(login(y,2),1)
        for i in range(1,pre_rounds+1):
            result(send(x,cmd(i,enter(i,False,2,1000))),i,resting=2)
            result(send(y,cmd(i,enter(i,True,2,1000,True))),i,filled=2,trades=[((2<<32)|i,(1<<32)|i,1000,2)])
        i=pre_rounds+1;result(send(x,cmd(i,enter(i,False,5,1000))),i,resting=5)
        trade=cmd(i,enter(i,True,5,1000,True));no_reply(y,trade);assert a.p.wait(timeout=10)==-signal.SIGKILL
        if replicated:same(a,b)
        else:assert a.path.read_bytes()!=b.path.read_bytes()
        b.promote(2*pre_rounds+(2 if replicated else 1));y=b.conn(st);ack(login(y,2),i+1 if replicated else i)
        r=send(y,trade);result(r,i,filled=5,trades=[((2<<32)|i,(1<<32)|i,1000,5)]);before=b.path.read_bytes();assert send(y,trade)==r;assert b.path.read_bytes()==before
        # Final journal matches primary even if the unacknowledged intent had to be retried.
        same(a,b);b.clean()
        print(f'PASS {hook}: {2*pre_rounds+1} acknowledged commands before in-flight SIGKILL; exact recovered fill, no duplicate append')

def unavailable(binary):
    with tempfile.TemporaryDirectory() as d, ExitStack() as st:
        root=pathlib.Path(d);a,b=pair(st,binary,root);x=a.conn(st);ack(login(x,1),1);b.kill()
        no_reply(x,cmd(1,enter(1,False,5,1000)));assert a.p.wait(timeout=10)==1
        # A restarted primary with an ahead local journal must refuse before opening client listener.
        c=Node(st,binary,b.path,'standby').ready();p=Node(st,binary,a.path,'primary',c.port);assert p.p.wait(timeout=10)==1
        c.clean()

def standby_crash(binary):
    with tempfile.TemporaryDirectory() as d, ExitStack() as st:
        root=pathlib.Path(d);b=Node(st,binary,root/'standby','standby',APEX_TEST_CRASH_STANDBY_BEFORE_REPLY='1').ready();a=Node(st,binary,root/'primary','primary',b.port).ready();x=a.conn(st);ack(login(x,1),1)
        req=cmd(1,enter(1,False,5,1000));no_reply(x,req);assert a.p.wait(timeout=10)==1 and b.p.wait(timeout=10)==-signal.SIGKILL;same(a,b)
        c=Node(st,binary,b.path,'standby').ready(1);c.promote(1);x=c.conn(st);ack(login(x,1),2);r=send(x,req);result(r,1,resting=5);same(a,c);c.clean()

def divergent_prefix(binary):
    with tempfile.TemporaryDirectory() as d, ExitStack() as st:
        root=pathlib.Path(d)
        for name,price in [('primary',1000),('standby',1001)]:
            n=Node(st,binary,root/name,'standby').ready();n.promote(0);x=n.conn(st);ack(login(x,1),1);result(send(x,cmd(1,enter(1,False,5,price))),1,resting=5);n.clean()
        b=Node(st,binary,root/'standby','standby').ready(1);a=Node(st,binary,root/'primary','primary',b.port);assert a.p.wait(timeout=10)==1;b.clean()
        print('PASS equal-count divergent prefix refused before client listener')

def main():
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('--rounds',type=int,default=100);a=p.parse_args();assert a.rounds>0
    load_failover(a.binary,a.rounds)
    boundary(a.binary,'APEX_TEST_CRASH_BEFORE_REPLICA',False);boundary(a.binary,'APEX_TEST_CRASH_AFTER_REPLICA',True,a.rounds)
    unavailable(a.binary);standby_crash(a.binary);divergent_prefix(a.binary)
    print('PASS pre-replica and post-replica SIGKILL; unavailable standby no acknowledgement; mismatched startup refused; standby commit-before-reply crash; exact retry and journal equality')
if __name__=='__main__':main()
