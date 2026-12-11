#!/usr/bin/env python3
"""Single-host, one-shot authority. No automatic rejoin or cross-host consensus."""
import argparse, fcntl, os, pathlib, selectors, signal, subprocess, sys, time

class Authority:
    def __init__(self, root, binary, timeout, hook=None):
        self.root=pathlib.Path(root).resolve();self.root.mkdir(mode=0o700,parents=True,exist_ok=True)
        self.lock=open(self.root/'authority.lock','a+b');fcntl.flock(self.lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        if any(p.name!='authority.lock' for p in self.root.iterdir()):raise RuntimeError('fresh cluster directory required; automatic restart/rejoin disabled')
        self.binary=str(pathlib.Path(binary).resolve());self.timeout=timeout;self.hook=hook
        self.sel=selectors.DefaultSelector();self.nodes={};self.epoch(1,1)
    def epoch(self, generation, owner):
        tmp=self.root/'fence.tmp'
        with open(tmp,'xb') as f:
            f.write(f'{generation} {owner}\n'.encode());f.flush();os.fsync(f.fileno())
        os.replace(tmp,self.root/'fence.epoch')
        fd=os.open(self.root,os.O_RDONLY|os.O_DIRECTORY)
        try:os.fsync(fd)
        finally:os.close(fd)
    def launch(self,node,role,port=None):
        env={k:v for k,v in os.environ.items() if not k.startswith('APEX_')}
        env.update(APEX_FENCE_PARENT=str(os.getpid()),APEX_FENCE_ROOT=str(self.root),APEX_FENCE_NODE=str(node),APEX_REPLICA_ROLE=role)
        if 'APEX_MOLD_PORT' in os.environ:env['APEX_MOLD_PORT']=os.environ['APEX_MOLD_PORT']
        if port is not None:env['APEX_REPLICA_PORT']=str(port)
        if role=='primary' and self.hook:env[self.hook[0]]=str(self.hook[1])
        p=subprocess.Popen([self.binary,'0',str(self.root/role)],env=env,stdout=subprocess.PIPE,bufsize=0)
        self.nodes[node]={'p':p,'buffer':b'','last':time.monotonic(),'port':None,'promoted':None}
        self.sel.register(p.stdout,selectors.EVENT_READ,node)
        self.wait_for(lambda:self.nodes[node]['port'] is not None,15)
        print(f'NODE {node} {p.pid} {self.nodes[node]["port"]}',flush=True)
    def pump(self,timeout):
        for key,_ in self.sel.select(timeout):
            n=self.nodes[key.data];data=os.read(key.fd,65536)
            if not data:self.sel.unregister(key.fileobj);continue
            n['buffer']+=data
            if len(n['buffer'])>65536:raise RuntimeError('child output overflow')
            while b'\n' in n['buffer']:
                line,n['buffer']=n['buffer'].split(b'\n',1)
                if line==b'HEARTBEAT':n['last']=time.monotonic()
                elif line.startswith(b'PORT '):n['port']=int(line.split()[1]);n['last']=time.monotonic()
                elif line.startswith(b'PROMOTED '):n['promoted']=int(line.split()[1])
                elif line==b'PROMOTION_REFUSED':print(f'REFUSED {key.data}',flush=True)
                elif line.startswith(b'RECOVERED ') or line==b'FINAL invariants=ok':pass
                else:raise RuntimeError(f'unexpected child output: {line!r}')
    def wait_for(self,predicate,timeout):
        end=time.monotonic()+timeout
        while not predicate():
            if time.monotonic()>=end:raise RuntimeError('authority wait timeout')
            self.pump(.05)
    def fence(self,node):
        p=self.nodes[node]['p']
        if p.poll() is None:p.kill() # Popen uses owned child identity; no external PID file.
        p.wait(timeout=10) # Never advance epoch unless kernel confirms termination.
        print(f'FENCED {node} {p.returncode}',flush=True)
    def run(self):
        self.launch(2,'standby');self.launch(1,'primary',self.nodes[2]['port'])
        print(f'ACTIVE 1 1 {self.nodes[1]["port"]}',flush=True)
        a,b=self.nodes[1],self.nodes[2]
        while True:
            self.pump(.05)
            if b['p'].poll() is not None or time.monotonic()-b['last']>self.timeout:
                self.fence(1);raise RuntimeError('standby unavailable; fail closed')
            if a['p'].poll() is not None or time.monotonic()-a['last']>self.timeout:break
        self.fence(1)
        if b['p'].poll() is not None:raise RuntimeError('standby unavailable after fencing')
        self.epoch(2,2);b['p'].send_signal(signal.SIGUSR1)
        self.wait_for(lambda:b['promoted'] is not None,10)
        print(f'ACTIVE 2 2 {b["port"]} {b["promoted"]}',flush=True)
        while True:
            self.pump(.05)
            if b['p'].poll() is not None or time.monotonic()-b['last']>self.timeout:
                self.fence(2);raise RuntimeError('promoted node unavailable; fail closed')
    def close(self):
        for n in self.nodes.values():
            p=n['p']
            if p.poll() is None:p.kill()
        for n in self.nodes.values():
            p=n['p'];p.wait(timeout=10);p.stdout.close()
        self.sel.close();self.lock.close()

def main():
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('root');p.add_argument('--timeout',type=float,default=3)
    g=p.add_mutually_exclusive_group();g.add_argument('--test-stop-before',type=int);g.add_argument('--test-stop-after',type=int)
    a=p.parse_args()
    if not .5<=a.timeout<=60:raise SystemExit('timeout must be 0.5–60 seconds')
    hook=('APEX_TEST_STOP_BEFORE_REPLICA',a.test_stop_before) if a.test_stop_before else ('APEX_TEST_STOP_AFTER_REPLICA',a.test_stop_after) if a.test_stop_after else None
    def stop(*_):raise KeyboardInterrupt
    signal.signal(signal.SIGTERM,stop)
    authority=Authority(a.root,a.binary,a.timeout,hook)
    try:authority.run()
    except KeyboardInterrupt:return 0
    except Exception as e:print(f'AUTHORITY FAIL CLOSED: {e}',file=sys.stderr);return 1
    finally:authority.close()
if __name__=='__main__':sys.exit(main())
