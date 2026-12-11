#!/usr/bin/env python3
"""Actual TCP clients and Linux process fences; independent expected fills."""
import argparse, os, pathlib, select, signal, socket, subprocess, sys, tempfile, time
from contextlib import ExitStack
from test_session import ack, cmd, enter, login, result, send
from test_replica import no_reply

SUPERVISOR=pathlib.Path(__file__).with_name('supervise.py')
class Cluster:
    def __init__(self,st,binary,root,*args):
        self.root=root;self.binary=binary;self.args=[sys.executable,str(SUPERVISOR),binary,str(root),'--timeout','2',*args]
        self.p=subprocess.Popen(self.args,stdout=subprocess.PIPE,bufsize=0);self.buffer=b'';st.callback(self.close)
        self.nodes={}
        for i in (2,1):
            tag,node,pid,port=self.line().split();assert tag=='NODE' and int(node)==i
            self.nodes[i]=(int(pid),int(port))
        assert self.line()==f'ACTIVE 1 1 {self.nodes[1][1]}'
    def line(self):
        end=time.monotonic()+20
        while b'\n' not in self.buffer:
            assert select.select([self.p.stdout],[],[],max(0,end-time.monotonic()))[0],'authority output timeout'
            b=os.read(self.p.stdout.fileno(),4096);assert b,'authority exited';self.buffer+=b
        line,self.buffer=self.buffer.split(b'\n',1);return line.decode()
    def conn(self,st,node):
        s=st.enter_context(socket.create_connection(('127.0.0.1',self.nodes[node][1]),timeout=10));s.settimeout(10);return s
    def promote(self,count):
        assert self.line()=='FENCED 1 -9';assert self.line()==f'ACTIVE 2 2 {self.nodes[2][1]} {count}'
        assert (self.root/'fence.epoch').read_text()=='2 2\n'
        try:os.kill(self.nodes[1][0],0)
        except ProcessLookupError:pass
        else:raise AssertionError('old primary still exists')
        try:s=socket.create_connection(('127.0.0.1',self.nodes[1][1]),timeout=1)
        except OSError:pass
        else:s.close();raise AssertionError('old primary still listening')
    def stale_start(self):
        env={k:v for k,v in os.environ.items() if not k.startswith('APEX_')}
        env.update(APEX_FENCE_PARENT=str(os.getpid()),APEX_FENCE_ROOT=str(self.root),APEX_FENCE_NODE='1',APEX_REPLICA_ROLE='primary',APEX_REPLICA_PORT=str(self.nodes[2][1]))
        before=(self.root/'primary').read_bytes()
        p=subprocess.run([self.binary,'0',str(self.root/'primary')],env=env,capture_output=True,text=True,timeout=5)
        assert p.returncode==1 and 'stale fence epoch' in p.stderr and not p.stdout,(p.returncode,p.stdout,p.stderr)
        assert (self.root/'primary').read_bytes()==before
    def close(self):
        if self.p.poll() is None:self.p.terminate()
        self.p.wait(timeout=15);self.p.stdout.close()

def same(root):
    for suffix in ('','.commit'):assert (root/('primary'+suffix)).read_bytes()==(root/('standby'+suffix)).read_bytes()

def scenario(binary,rounds,mode):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        root=pathlib.Path(d);i=rounds+1;hook=[] if mode=='kill' else [f'--test-stop-{mode}',str(2*rounds+2)]
        c=Cluster(st,binary,root,*hook)
        # Promotion before authority advances the epoch must fail, even with a direct signal.
        os.kill(c.nodes[2][0],signal.SIGUSR1);assert c.line()=='REFUSED 2'
        second=subprocess.run(c.args,capture_output=True,timeout=5);assert second.returncode!=0
        x,y=c.conn(st,1),c.conn(st,1);ack(login(x,1),1);ack(login(y,2),1)
        for n in range(1,i):
            result(send(x,cmd(n,enter(n,False,2,1000))),n,resting=2)
            result(send(y,cmd(n,enter(n,True,2,1000,True))),n,filled=2,trades=[((2<<32)|n,(1<<32)|n,1000,2)])
        maker=cmd(i,enter(i,False,5,1000));mr=send(x,maker);result(mr,i,resting=5)
        trade=cmd(i,enter(i,True,5,1000,True))
        if mode=='kill':
            # Acknowledged final fill must survive actual SIGKILL.
            expected=send(y,trade);result(expected,i,filled=5,trades=[((2<<32)|i,(1<<32)|i,1000,5)])
            os.kill(c.nodes[1][0],signal.SIGKILL)
        else:
            no_reply(y,trade)
        committed=2*rounds+(1 if mode=='before' else 2)
        c.promote(committed);c.stale_start()
        x,y=c.conn(st,2),c.conn(st,2);ack(login(x,1),i+1);ack(login(y,2),i if mode=='before' else i+1)
        assert send(x,maker)==mr
        r=send(y,trade);result(r,i,filled=5,trades=[((2<<32)|i,(1<<32)|i,1000,5)])
        if mode=='kill':assert r==expected
        before=(root/'standby').read_bytes();assert send(y,trade)==r;assert (root/'standby').read_bytes()==before;same(root)
        # A second aggressor cannot fill the already consumed resting order.
        result(send(y,cmd(i+1,enter(i+1,True,5,1000,True))),i+1,cancelled=5,trades=[])
        print(f'PASS {mode}: {2*rounds+1+(mode=="kill")} acknowledged commands; epoch 2 after primary death; retry exact; no duplicate append/fill; stale startup and early promotion refused',flush=True)

def authority_death(binary):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        c=Cluster(st,binary,pathlib.Path(d));fds=[os.pidfd_open(c.nodes[i][0]) for i in (1,2)]
        try:
            c.p.kill();c.p.wait(timeout=5)
            for fd in fds:assert select.select([fd],[],[],10)[0],'child survived authority death'
            assert (c.root/'fence.epoch').read_text()=='1 1\n'
            p=subprocess.run(c.args,capture_output=True,timeout=5);assert p.returncode!=0
        finally:
            for fd in fds:os.close(fd)
        print('PASS authority SIGKILL: both children terminated, automatic reuse refused',flush=True)

def standby_loss(binary):
    with tempfile.TemporaryDirectory() as d,ExitStack() as st:
        c=Cluster(st,binary,pathlib.Path(d));os.kill(c.nodes[2][0],signal.SIGKILL)
        assert c.line()=='FENCED 1 -9';assert c.p.wait(timeout=10)==1
        assert (c.root/'fence.epoch').read_text()=='1 1\n'
        print('PASS standby loss: primary fenced, no promotion',flush=True)

def main():
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('--rounds',type=int,default=100);a=p.parse_args();assert a.rounds>0
    for mode in ('before','after','kill'):scenario(a.binary,a.rounds,mode)
    authority_death(a.binary);standby_loss(a.binary)
if __name__=='__main__':main()
