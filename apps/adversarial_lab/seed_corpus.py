import pathlib,struct,subprocess,sys
out=pathlib.Path(sys.argv[1]); wire=out/'wire'; itch=out/'itch';wire.mkdir(parents=True,exist_ok=True);itch.mkdir(parents=True,exist_ok=True)
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'persistent_session_lab'))
from test_session import enter,cancel,frame
p=enter(1,True,5,1000);q=cancel(1);l=b'LAPEX01LABPASS001APEX000001'+b' '*19+b'1'
u=b'U'+struct.pack('!IIIQ',1,2,5,1000)+b'0YN'+b' '*14+b'\0\0'
for i,b in enumerate([p,q,l,u,frame(p)+frame(q),frame(l),b'\0\0',b'\xff\xff',frame(p)[:-1],b'\x20\x00'+b'X'*8192]):(wire/str(i)).write_bytes(b)
subprocess.run([sys.executable,str(pathlib.Path(__file__).resolve().parents[1]/'real_itch_bench'/'fixture.py'),str(itch/'valid')],check=True)
b=(itch/'valid').read_bytes()
for i,x in enumerate([b[:-1],b[:2],b'\0\0',b[:70],b[:100]+b'\xff'+b[101:]]):(itch/str(i)).write_bytes(x)
