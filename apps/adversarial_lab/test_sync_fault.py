import os,pathlib,shutil,subprocess,sys,tempfile
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'persistent_session_lab'))
from test_session import cmd,enter,frame,recv,result,send
from test_recovery import server,connect
from test_committed import marker,read_marker
binary,lib=map(os.path.abspath,sys.argv[1:3])
with tempfile.TemporaryDirectory() as d:
    base=pathlib.Path(d)/'base'; a=cmd(1,enter(1,False,5,1000)); b=cmd(1,enter(1,True,3,1000,True))
    with server(binary,base,0) as (_,port):
        with connect(port,1,1) as s:ra=send(s,a);result(ra,1,resting=5)
    # Existing journal recovery syncs its first input and final journal; new input/output are 3/4.
    for kind,nth in [('fdatasync',3),('fdatasync',4),('fsync',1),('fsync',2)]:
        j=pathlib.Path(d)/f'{kind}-{nth}';shutil.copyfile(base,j);shutil.copyfile(marker(base),marker(j))
        env=dict(os.environ,LD_PRELOAD=lib,APEX_FAIL_SYNC_KIND=kind,APEX_FAIL_SYNC_NTH=str(nth))
        p=subprocess.Popen([binary,'0',str(j)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,env=env)
        try:
            assert p.stdout.readline().strip()=='RECOVERED 1'; port=int(p.stdout.readline().split()[1])
            with connect(port,2,1) as s:
                s.sendall(frame(b))
                try:recv(s);raise AssertionError('ack escaped failed sync')
                except (EOFError,ConnectionResetError):pass
            out,err=p.communicate(timeout=10);assert p.returncode==1 and 'INJECTED sync EIO' in err,(out,err,p.returncode)
        finally:
            if p.poll() is None:p.kill();p.wait()
        # The failed syscall may still leave bytes on disk. Recovery may commit the intent.
        # Here writes precede the injected sync, so the input exists and must replay once.
        with server(binary,j,2) as (_,port):
            with connect(port,1,2) as s:assert send(s,a)==ra
            with connect(port,2,2) as s:
                rb=send(s,b);result(rb,1,filled=3,trades=[((2<<32)|1,(1<<32)|1,1000,3)]);assert send(s,b)==rb
            assert read_marker(j)==(2,j.stat().st_size)
        print(f'PASS {kind} call {nth}: no acknowledgement on EIO; committed maker and exact taker retry preserved')
