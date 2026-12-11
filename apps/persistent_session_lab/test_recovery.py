#!/usr/bin/env python3
"""Independent socket fixtures; exact responses across process deaths."""
import argparse
import pathlib
import signal
import socket
import subprocess
import tempfile
from contextlib import contextmanager
from test_session import ack, cmd, enter, cancel, err, frame, login, result, send, recv

@contextmanager
def server(binary, journal, count, crash=0):
    args=[binary,'0',str(journal)] + ([str(crash)] if crash else [])
    p=subprocess.Popen(args,stdout=subprocess.PIPE,stderr=None,text=True)
    try:
        # Outer runner applies a timeout to the whole suite, including startup.
        assert p.stdout.readline().strip()==f'RECOVERED {count}'
        line=p.stdout.readline();assert line.startswith('PORT '),line
        yield p,int(line.split()[1])
    finally:
        if p.poll() is None:
            p.terminate();out,_=p.communicate(timeout=10)
            assert p.returncode==0 and 'FINAL invariants=ok' in out,(p.returncode,out)
        p.stdout.close()

def connect(port,owner,seq):
    s=socket.create_connection(('127.0.0.1',port),timeout=5)
    s.settimeout(5)
    try:ack(login(s,owner),seq)
    except BaseException:s.close();raise
    return s

def dead(p):
    p.kill();assert p.wait(timeout=10)==-signal.SIGKILL

def refuse(binary,path):
    p=subprocess.run([binary,'0',str(path)],capture_output=True,text=True,timeout=10)
    assert p.returncode==1 and 'PORT ' not in p.stdout,(p.returncode,p.stdout,p.stderr)

def run(binary,rounds):
    with tempfile.TemporaryDirectory() as tmp:
        j=pathlib.Path(tmp)/'session.log';count=0;sa=sb=1
        for i in range(rounds):
            a=cmd(sa,enter(i+1,False,5,1000)); b=cmd(sb,enter(i+1,True,3,1000,True)); c=cmd(sa+1,cancel(i+1))
            # Acknowledged maker survives SIGKILL. Also refuse a second writer.
            with server(binary,j,count) as (p,port):
                with connect(port,1,sa) as s:
                    ra=send(s,a);result(ra,sa,resting=5);assert send(s,a)==ra
                    if i==0:refuse(binary,j)
                dead(p)
            count+=1
            # Kill precisely after successful sync of taker and before reply enqueue.
            with server(binary,j,count,count+1) as (p,port):
                with connect(port,1,sa+1) as s:assert send(s,a)==ra
                with connect(port,2,sb) as s:
                    s.sendall(frame(b))
                    try:recv(s);raise AssertionError('reply escaped crash boundary')
                    except (EOFError,ConnectionResetError):pass
                assert p.wait(timeout=10)==-signal.SIGKILL
            count+=1
            with server(binary,j,count) as (p,port):
                with connect(port,2,sb+1) as s:
                    rb=send(s,b);result(rb,sb,filled=3,trades=[((2<<32)|(i+1),(1<<32)|(i+1),1000,3)]);assert send(s,b)==rb
                    err(send(s,cmd(sb,enter(i+1,True,4,1000,True))),5,sb+1)
                with connect(port,1,sa+1) as s:
                    rc=send(s,c);result(rc,sa+1,code=1,cancelled=2)
                dead(p)
            count+=1;sa+=2;sb+=1
        # Malformed OUCH consumes sequence and its business rejection is recoverable.
        invalid=cmd(sa,b'Z')
        with server(binary,j,count) as (p,port):
            with connect(port,1,sa) as s:
                ri=send(s,invalid);result(ri,sa,code=2)
            dead(p)
        count+=1
        data=j.read_bytes();assert len(data)==82*count
        # Real partial append of each possible byte length of a valid next record.
        new=cmd(sa+1,enter(rounds+1,True,1,950))
        with server(binary,j,count) as (_,port):
            with connect(port,1,sa+1) as s:result(send(s,new),sa+1,resting=1)
        tail=j.read_bytes()[len(data):];assert len(tail)==82
        trial=pathlib.Path(tmp)/'trial.log'
        for n in range(1,82):
            trial.write_bytes(data+tail[:n])
            with server(binary,trial,count) as (_,port):
                with connect(port,1,sa+1) as s:assert send(s,invalid)==ri
            assert trial.read_bytes()==data
        # Full-sized corrupted final record and middle record must fail closed.
        for offset in (0, len(data)-1):
            bad=bytearray(data);bad[offset]^=1;trial.write_bytes(bad);refuse(binary,trial)
            assert trial.read_bytes()==bad
        print(f'PASS {rounds} trade cycles; {rounds} post-sync/pre-reply SIGKILLs; {2*rounds+1} acknowledged-command SIGKILLs; 81 partial tails; 2 corrupt records refused; second writer refused')
        print(f'PASS {count} complete records before tail experiments; exact retry replies, risk/book recovery and final invariants')
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('--rounds',type=int,default=30);a=p.parse_args();assert a.rounds>0;run(a.binary,a.rounds)
