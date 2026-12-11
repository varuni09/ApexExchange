#!/usr/bin/env python3
"""Independent marker/record checks. All tests use isolated disposable paths."""
import argparse, os, pathlib, signal, struct, subprocess, tempfile, zlib
from test_session import cmd, enter, cancel, frame, result, send, recv
from test_recovery import connect, dead, refuse, server


def marker(path):
    return pathlib.Path(str(path)+'.commit')


def read_marker(path):
    data=marker(path).read_bytes()
    magic,seq,end,crc=struct.unpack('!IQQI',data)
    assert magic==0x41574331 and crc==zlib.crc32(data[:20])
    return seq,end


def parse(data):
    records=[];pos=0
    while pos<len(data):
        magic,kind,seq,n=struct.unpack_from('!IBQI',data,pos)
        end=pos+17+n+4
        assert magic==0x41505833 and kind in (1,2) and end<=len(data)
        assert zlib.crc32(data[pos:end-4])==struct.unpack_from('!I',data,end-4)[0]
        records.append((kind,seq,pos,end));pos=end
    return records


def crash(binary,path,request,hook,seq):
    p=subprocess.Popen([binary,'0',str(path)],stdout=subprocess.PIPE,text=True,env=dict(os.environ,**{hook:str(seq)}))
    try:
        assert p.stdout.readline().strip()==f'RECOVERED {seq-1}'
        port=int(p.stdout.readline().split()[1])
        with connect(port,1,seq) as s:
            s.sendall(frame(request))
            try:recv(s);raise AssertionError('reply escaped commit boundary')
            except (EOFError,ConnectionResetError):pass
        assert p.wait(timeout=10)==-signal.SIGKILL
    finally:
        if p.poll() is None:p.kill();p.wait()
        p.stdout.close()


def run(binary,legacy):
    with tempfile.TemporaryDirectory() as tmp:
        j=pathlib.Path(tmp)/'live'; trial=pathlib.Path(tmp)/'trial'
        a=cmd(1,enter(1,False,5,1000)); b=cmd(2,cancel(1)); c=cmd(3,b'Z')
        with server(binary,j,0) as (_,port):
            assert read_marker(j)==(0,0)
            with connect(port,1,1) as s:
                ra=send(s,a);result(ra,1,resting=5)
                assert read_marker(j)==(1,j.stat().st_size)
                refuse(binary,j)
        prefix=j.read_bytes(); old_marker=marker(j).read_bytes()
        with server(binary,j,1) as (p,port):
            with connect(port,1,2) as s:
                rb=send(s,b);result(rb,2,code=1,cancelled=5)
                assert read_marker(j)==(2,j.stat().st_size)
            dead(p)
        full=j.read_bytes(); new_marker=marker(j).read_bytes(); records=parse(full)
        assert len(records)==4 and len(prefix)==records[2][2]
        # Every truncation of the committed final input/output pair must fail closed.
        for n in range(len(prefix),len(full)):
            trial.write_bytes(full[:n]);marker(trial).write_bytes(new_marker)
            refuse(binary,trial);assert trial.read_bytes()==full[:n] and marker(trial).read_bytes()==new_marker
        # A damaged or absent marker is never reconstructed automatically.
        trial.write_bytes(full); marker(trial).unlink();refuse(binary,trial);assert trial.read_bytes()==full
        marker(trial).write_bytes(new_marker[:-1]);refuse(binary,trial)
        bad=bytearray(new_marker);bad[-1]^=1;marker(trial).write_bytes(bad);refuse(binary,trial)
        marker(trial).write_bytes(new_marker);trial.unlink();refuse(binary,trial);assert not trial.exists()
        # Same log truncations are recoverable only when above the committed boundary.
        for n in range(len(prefix),len(full)+1):
            trial.write_bytes(full[:n]);marker(trial).write_bytes(old_marker)
            recovered=1 if n<records[2][3] else 2
            with server(binary,trial,recovered) as (_,port):
                with connect(port,1,recovered+1) as s:assert send(s,b)==rb
            assert trial.read_bytes()==full and marker(trial).read_bytes()==new_marker
        # Four exact process-death boundaries plus existing post-commit crash hook.
        hooks=['APEX_TEST_CRASH_AFTER_INPUT','APEX_TEST_CRASH_BEFORE_WATERMARK','APEX_TEST_CRASH_BEFORE_WATERMARK_RENAME','APEX_TEST_CRASH_AFTER_WATERMARK_RENAME']
        reply=None
        for hook in hooks:
            trial.write_bytes(full);marker(trial).write_bytes(new_marker)
            crash(binary,trial,c,hook,3)
            with server(binary,trial,3) as (_,port):
                with connect(port,1,4) as s:
                    r=send(s,c);result(r,3,code=2)
                    if reply is not None:assert r==reply
                    reply=r
            assert read_marker(trial)==(3,trial.stat().st_size)
        trial.write_bytes(full);marker(trial).write_bytes(new_marker)
        with server(binary,trial,2,3) as (p,port):
            with connect(port,1,3) as s:
                s.sendall(frame(c))
                try:recv(s);raise AssertionError('reply escaped postcommit crash')
                except (EOFError,ConnectionResetError):pass
            assert p.wait(timeout=10)==-signal.SIGKILL
        assert read_marker(trial)==(3,trial.stat().st_size)
        with server(binary,trial,3) as (_,port):
            with connect(port,1,4) as s:assert send(s,c)==reply
        # Corrupted committed bytes cannot be silently repaired.
        trial.write_bytes(full[:-1]+bytes([full[-1]^1]));marker(trial).write_bytes(new_marker);refuse(binary,trial)
        # A marker with valid CRC but wrong offset must be rejected.
        trial.write_bytes(full);bad=struct.pack('!IQQ',0x41574331,2,len(full)-1);marker(trial).write_bytes(bad+struct.pack('!I',zlib.crc32(bad)));refuse(binary,trial)
        if legacy:
            refuse(legacy,j);assert j.read_bytes()==full
            old=pathlib.Path(tmp)/'old'
            with server(legacy,old,0) as (_,port):
                with connect(port,1,1) as s:assert send(s,a)==ra
            raw=old.read_bytes();refuse(binary,old);assert old.read_bytes()==raw
        print(f'PASS {len(full)-len(prefix)} committed truncations refused; {len(full)-len(prefix)+1} uncommitted tails recovered; five crash boundaries; missing/corrupt watermark, missing journal, corrupt record and wrong boundary refused; exact retry; exclusive writer; legacy isolation')

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('binary');p.add_argument('--legacy');a=p.parse_args();run(a.binary,a.legacy)
