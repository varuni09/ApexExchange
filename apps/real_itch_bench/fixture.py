#!/usr/bin/env python3
"""Small synthetic framing fixture; never label this real market data."""
import pathlib,struct,sys
p=pathlib.Path(sys.argv[1]); out=bytearray()
def frame(t,n,loc=1,fields=()):
    b=bytearray(n); b[0]=ord(t); b[1:3]=loc.to_bytes(2,'big')
    for off,val in fields: b[off:off+len(val)]=val
    out.extend(struct.pack('>H',n)+b)
def u(x,n): return x.to_bytes(n,'big')
def add(t,oid,side,price,qty,loc=1,symbol=b'APEX    '):
    frame(t,36 if t=='A' else 40,loc,[(11,u(oid,8)),(19,side),(20,u(qty,4)),(24,symbol),(32,u(price,4))])
frame('S',12,0,[(11,b'O')]);frame('R',39,1,[(11,b'APEX    ')]);frame('R',39,2,[(11,b'OTHER   ')])
add('A',1,b'B',100000,10);add('F',2,b'B',100000,20);add('A',3,b'S',99000,15) # intentionally crossed display; do not invent fills
add('A',50,b'B',20000,5,2,b'OTHER   ')
frame('E',31,1,[(11,u(1,8)),(19,u(4,4)),(23,u(10,8))]);frame('X',23,1,[(11,u(2,8)),(19,u(5,4))]);frame('U',35,1,[(11,u(1,8)),(19,u(4,8)),(27,u(7,4)),(31,u(100000,4))]);frame('C',36,1,[(11,u(3,8)),(19,u(15,4)),(23,u(11,8)),(31,b'Y'),(32,u(99000,4))]);frame('D',19,1,[(11,u(2,8))]);add('A',5,b'S',101000,8);frame('S',12,0,[(11,b'C')]);p.write_bytes(out)
