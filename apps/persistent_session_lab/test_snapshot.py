#!/usr/bin/env python3
"""Checkpoint vs full replay, FIFO, cumulative fills, retries and atomic publication."""
import argparse, os, pathlib, random, signal, struct, subprocess, tempfile, zlib
from contextlib import contextmanager, ExitStack
from test_session import cmd, enter, cancel, frame, result, send, recv, pack
from test_recovery import connect, dead, refuse
from test_committed import marker, read_marker

def snapshot(p):return pathlib.Path(str(marker(p))+'.snapshot')
def verify(p,seq):
    b=snapshot(p).read_bytes();magic,n,end,h=struct.unpack_from('!IQQQ',b)
    assert magic==0x41505331 and n==seq and end<=p.stat().st_size and zlib.crc32(b[:-4])==struct.unpack('!I',b[-4:])[0]
    v=14695981039346656037
    for x in p.read_bytes()[:end]:v=((v^x)*1099511628211)&((1<<64)-1)
    assert v==h
    return b

@contextmanager
def launch(binary,path,count,restored,**extra):
    env=dict(os.environ);env.update({k:str(v) for k,v in extra.items()})
    p=subprocess.Popen([binary,'0',str(path)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,env=env)
    try:
        if restored is not None:assert p.stderr.readline().strip()==f'SNAPSHOT restored={restored}'
        assert p.stdout.readline().strip()==f'RECOVERED {count}'
        port=int(p.stdout.readline().split()[1]);yield p,port
    finally:
        if p.poll() is None:
            p.terminate();out,err=p.communicate(timeout=10);assert p.returncode==0 and 'FINAL invariants=ok' in out,(out,err)
        p.stdout.close();p.stderr.close()

def copy(src,dst,with_snapshot=True):
    dst.write_bytes(src.read_bytes());marker(dst).write_bytes(marker(src).read_bytes())
    if with_snapshot:snapshot(dst).write_bytes(snapshot(src).read_bytes())
    elif snapshot(dst).exists():snapshot(dst).unlink()

def run(binary):
    with tempfile.TemporaryDirectory() as d:
        root=pathlib.Path(d);j=root/'live';baseline=root/'baseline';trial=root/'trial'
        a=cmd(1,enter(1,False,8,1000));b=cmd(2,enter(2,False,5,1000));c=cmd(1,enter(1,True,3,1000,True));reject=cmd(3,b'Z')
        with launch(binary,j,0,0) as (_,port):
            with connect(port,1,1) as s:
                ra=send(s,a);result(ra,1,resting=8);result(send(s,b),2,resting=5)
            with connect(port,2,1) as s:rc=send(s,c);result(rc,1,filled=3,trades=[((2<<32)|1,(1<<32)|1,1000,3)])
            with connect(port,1,3) as s:rr=send(s,reject);result(rr,3,code=2)
        old=verify(j,4);copy(j,baseline)
        # Leave a durable suffix after a snapshot, then die before clean shutdown.
        reduce=cmd(4,cancel(1,6)) # 3 previously filled; leaves 3 (not 6)
        with launch(binary,j,4,4) as (p,port):
            with connect(port,1,4) as s:assert send(s,reject)==rr;result(send(s,reduce),4,code=1,resting=3,cancelled=2)
            dead(p)
        assert snapshot(j).read_bytes()==old;copy(j,baseline)
        def suffix(path,restore):
            with launch(binary,path,5,restore,**({'APEX_FULL_REPLAY':1} if restore is None else {})) as (_,port):
                with connect(port,2,2) as s:
                    assert send(s,c)==rc
                    take=cmd(2,enter(2,True,5,1000,True));r=send(s,take);result(r,2,filled=5,trades=[((2<<32)|2,(1<<32)|1,1000,3),((2<<32)|2,(1<<32)|2,1000,2)])
                with connect(port,1,5) as s:
                    # high-water order reference and remaining FIFO maker quantity preserved.
                    duplicate=send(s,cmd(5,enter(2,False,1,1000)));result(duplicate,5,code=4)
                    x=send(s,cmd(6,cancel(2)));result(x,6,code=1,cancelled=3)
                return r,duplicate,x
        assert suffix(j,4)==suffix(baseline,None)
        assert j.read_bytes()==baseline.read_bytes() and marker(j).read_bytes()==marker(baseline).read_bytes()
        assert verify(j,8)==verify(baseline,8)
        # Two real process deaths on snapshot publication, before and after atomic rename.
        req=cmd(7,enter(3,True,2,900))
        for hook,expected in [('APEX_TEST_CRASH_BEFORE_SNAPSHOT_RENAME',8),('APEX_TEST_CRASH_AFTER_SNAPSHOT_RENAME',9)]:
            copy(j,trial)
            with launch(binary,trial,8,8,APEX_SNAPSHOT_EVERY=1,**{hook:9}) as (p,port):
                with connect(port,1,7) as s:
                    s.sendall(frame(req))
                    try:recv(s);raise AssertionError('unexpected acknowledgement')
                    except (EOFError,ConnectionResetError):pass
                assert p.wait(timeout=10)==-signal.SIGKILL
            verify(trial,expected);assert read_marker(trial)[0]==9
            with launch(binary,trial,9,expected) as (_,port):
                with connect(port,1,8) as s:result(send(s,req),7,resting=2)
            verify(trial,9)
        # Invalid snapshot, mismatched journal prefix, and snapshot ahead of commit fail closed.
        copy(j,trial);raw=snapshot(trial).read_bytes();snapshot(trial).write_bytes(raw[:-1]+bytes([raw[-1]^1]));refuse(binary,trial)
        copy(j,trial);raw=trial.read_bytes();trial.write_bytes(raw[:25]+bytes([raw[25]^1])+raw[26:]);refuse(binary,trial)
        copy(j,trial);raw=snapshot(trial).read_bytes();bad=raw[:4]+struct.pack('!Q',9)+raw[12:-4];snapshot(trial).write_bytes(bad+struct.pack('!I',zlib.crc32(bad)));refuse(binary,trial)
        copy(j,trial,False)
        with launch(binary,trial,8,0) as (_,port):
            with connect(port,1,7) as s:result(send(s,req),7,resting=2)
        verify(trial,9)
        print('PASS complete state checkpoint; stale-prefix suffix replay; exact full-replay journal/replies/checkpoint equality; FIFO, cumulative fills and duplicate reference; two snapshot SIGKILL boundaries; three invalid snapshots/prefixes refused; missing snapshot full replay')
def randomized(binary):
    rng=random.Random(2027); seq=[1]*4;refs=[1]*4;stream=[]
    for _ in range(300):
        owner=rng.randrange(4);r=rng.randrange(10);ref=refs[owner];side=bool(rng.randrange(2));q=rng.randrange(1,120);px=rng.randrange(995,1006)
        if r<6:
            flags=rng.choice([0,1,2,4,5,6]);payload=enter(ref,side,q,px);refs[owner]+=1
        elif r<8:
            flags=0;payload=cancel(rng.randrange(1,max(ref,2)),rng.randrange(0,15))
        else:
            flags=rng.choice([0,1,2,4]);old=rng.randrange(1,max(ref,2));payload=b'U'+pack('IIIQ',old,ref,q,px)+b'0YN'+b' '*14+b'\0\0';refs[owner]+=1
        stream.append((owner+1,seq[owner],cmd(seq[owner],payload,flags)));seq[owner]+=1
    with tempfile.TemporaryDirectory() as d:
        j=pathlib.Path(d)/'checkpoint';full=pathlib.Path(d)/'full';expected=[]
        def apply(port,batch):
            with ExitStack() as st:
                sockets={};out=[]
                for owner,seq,req in batch:
                    if owner not in sockets:sockets[owner]=st.enter_context(connect(port,owner,seq))
                    reply=send(sockets[owner],req);assert reply[0:1]==b'R' and int.from_bytes(reply[1:9],'big')==seq
                    assert send(sockets[owner],req)==reply;out.append(reply)
                return out
        for start in range(0,len(stream),50):
            with launch(binary,j,start,start) as (_,port):expected.extend(apply(port,stream[start:start+50]))
            verify(j,start+50)
        with launch(binary,full,0,None,APEX_FULL_REPLAY=1) as (_,port):assert apply(port,stream)==expected
        assert j.read_bytes()==full.read_bytes() and marker(j).read_bytes()==marker(full).read_bytes() and verify(j,300)==verify(full,300)
        print('PASS 300 seeded mixed-policy commands, 6 checkpoint batches, exact replies, retry caches, journal and final checkpoint equal to uninterrupted execution')

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('binary');a=p.parse_args();run(a.binary);randomized(a.binary)
