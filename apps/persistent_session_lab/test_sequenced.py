#!/usr/bin/env python3
"""Independent byte-level log parser plus TCP and real-process crash fixtures."""
import argparse, os, pathlib, signal, struct, subprocess, tempfile, zlib
from contextlib import contextmanager
from test_session import ack, cmd, enter, cancel, err, frame, login, result, send, recv
from test_recovery import connect, dead, refuse, server

def parse(data):
    records=[]; pos=0
    while pos<len(data):
        magic,kind,seq,n=struct.unpack_from('!IBQI',data,pos)
        assert magic==0x41505832 and kind in (1,2)
        end=pos+17+n+4; assert end<=len(data)
        assert zlib.crc32(data[pos:end-4])==struct.unpack_from('!I',data,end-4)[0]
        records.append((kind,seq,data[pos+17:end-4],pos,end));pos=end
    return records

def run(binary, legacy):
    with tempfile.TemporaryDirectory() as tmp:
        j=pathlib.Path(tmp)/'v2.log'; trial=pathlib.Path(tmp)/'trial.log'
        a=cmd(1,enter(1,False,5,1000)); b=cmd(1,enter(1,True,3,1000,True)); c=cmd(2,cancel(1)); d=cmd(3,b'Z')
        with server(binary,j,0) as (p,port):
            with connect(port,1,1) as s:
                ra=send(s,a);result(ra,1,resting=5);assert send(s,a)==ra
                err(send(s,cmd(3,b'Z')),6,2)
            dead(p)
        # Crash after input fsync, before application. Recovery must complete it once.
        env=dict(os.environ,APEX_TEST_CRASH_AFTER_INPUT='2')
        p=subprocess.Popen([binary,'0',str(j)],stdout=subprocess.PIPE,text=True,env=env)
        try:
            assert p.stdout.readline().strip()=='RECOVERED 1';port=int(p.stdout.readline().split()[1])
            with connect(port,2,1) as s:
                s.sendall(frame(b))
                try:recv(s);raise AssertionError('response before output commit')
                except (EOFError,ConnectionResetError):pass
            assert p.wait(timeout=10)==-signal.SIGKILL
        finally:
            if p.poll() is None:p.kill();p.wait()
            p.stdout.close()
        raw_intent=j.read_bytes();assert [(r[0],r[1]) for r in parse(raw_intent)]==[(1,1),(2,1),(1,2)]
        with server(binary,j,2) as (p,port):
            with connect(port,2,2) as s:
                rb=send(s,b);result(rb,1,filled=3,trades=[((2<<32)|1,(1<<32)|1,1000,3)]);assert send(s,b)==rb
            with connect(port,1,2) as s:
                rc=send(s,c);result(rc,2,code=1,cancelled=2)
                rd=send(s,d);result(rd,3,code=2);assert send(s,d)==rd
            dead(p)
        data=j.read_bytes(); records=parse(data)
        assert len(records)==8
        for i,(owner,req,reply) in enumerate([(1,a,ra),(2,b,rb),(1,c,rc),(1,d,rd)],1):
            assert records[2*i-2][:3]==(1,i,struct.pack('!I',owner)+req)
            assert records[2*i-1][:3]==(2,i,frame(reply))
        # Replay exact log bytes with no duplicate append.
        with server(binary,j,4) as (_,port):
            with connect(port,1,4) as s:assert send(s,d)==rd
        assert j.read_bytes()==data
        # Valid CRC but changed output bytes must be rejected, not merely CRC-checked.
        bad=bytearray(data);start,end=records[3][3:];bad[start+17+5]^=1
        bad[end-4:end]=struct.pack('!I',zlib.crc32(bad[start:end-4]));trial.write_bytes(bad);refuse(binary,trial);assert trial.read_bytes()==bad
        # Complete bad input CRC also fails closed.
        bad=bytearray(data);bad[records[0][4]-1]^=1;trial.write_bytes(bad);refuse(binary,trial);assert trial.read_bytes()==bad
        # Each partial output tail of the last command is regenerated from input.
        start,end=records[-1][3:];noutput=end-start
        for n in range(noutput):
            trial.write_bytes(data[:start+n])
            with server(binary,trial,4) as (_,port):
                with connect(port,1,4) as s:assert send(s,d)==rd
            assert trial.read_bytes()==data
        # Incomplete input tail is discarded; retry is a fresh admission.
        start,end=records[-2][3:];ninput=end-start
        for n in range(1,ninput):
            trial.write_bytes(data[:start+n])
            with server(binary,trial,3) as (_,port):
                with connect(port,1,3) as s:assert send(s,d)==rd
            assert trial.read_bytes()==data
        # A valid legacy journal is rejected without mutation by the new binary.
        if legacy:
            old=pathlib.Path(tmp)/'legacy.log'
            with server(legacy,old,0) as (_,port):
                with connect(port,1,1) as s:result(send(s,a),1,resting=5)
            raw=old.read_bytes();refuse(binary,old);assert old.read_bytes()==raw
            refuse(legacy,j);assert j.read_bytes()==data
        post=pathlib.Path(tmp)/"post.log"
        with server(binary,post,0,1) as (p,port):
            with connect(port,1,1) as s:
                s.sendall(frame(a))
                try:recv(s);raise AssertionError("response before crash")
                except (EOFError,ConnectionResetError):pass
            assert p.wait(timeout=10)==-signal.SIGKILL
        raw=post.read_bytes();assert len(parse(raw))==2
        with server(binary,post,1) as (_,port):
            with connect(port,1,2) as s:assert send(s,a)==ra
        assert post.read_bytes()==raw
        print(f'PASS exact input/output pairs including business reject; pre-apply and post-output-sync SIGKILLs; {noutput} output-tail and {ninput-1} input-tail recoveries; valid-CRC wrong reply refused; corrupt input refused; legacy format refused')
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('--legacy');a=p.parse_args();run(a.binary,a.legacy)
