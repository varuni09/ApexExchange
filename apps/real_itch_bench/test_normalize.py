import pathlib,sys,tempfile
from normalize import normalize
source=pathlib.Path(sys.argv[1]).read_bytes()
with tempfile.TemporaryDirectory() as d:
 p=pathlib.Path(d); f=p/'bad.itch'; bad=bytearray(source)
 # Locate the E record and alter its executed shares.
 off=0
 while off<len(bad):
  n=int.from_bytes(bad[off:off+2],'big'); pos=off+2
  if bad[pos]==ord('E'): bad[pos+19:pos+23]=(999999).to_bytes(4,'big');break
  off=pos+n
 for data in (source[:-1],source[:-14],bad):
  f.write_bytes(data)
  try: normalize(f,'APEX',p,3)
  except ValueError: pass
  else: raise AssertionError('invalid feed accepted')
print('PASS truncated frame, missing end marker and invalid reduction refused')
