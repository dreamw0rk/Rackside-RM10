"""Turn a synthetic mixed-panel test into a 25 Mbit/s HEVC-only loop."""
import struct
from pathlib import Path
import sys

def sei(gen, mask, payload):
    partial=mask!=b'\xff'*202+b'\x0f'
    tag=bytes.fromhex('3245c57371b642839aa63132324856')+bytes([2 if partial else 1])
    rbsp=struct.pack('>I',gen|0x80000000)+(mask if partial else b'')+payload
    q,r=divmod(len(rbsp)+16,255)
    out=bytearray(b'\0\0\0\1\x50\1\5'+b'\xff'*q+bytes([r])+tag)
    for b in rbsp:
        if b<=3 and out[-2:]==b'\0\0':
            out.append(3)
        out.append(b)
    return out+b'\x80'

def assemble(path):
    packets=[]
    with open(path,'rb') as f:
        if f.read(8)==b'rga_api ':
            assert f.readline(64)==b'version 1.10.6_[3]\n'
        else: f.seek(0)
        generation=0
        for i in range(180):
            _,extra=struct.unpack('<II',f.read(8))
            mask=f.read(203)
            idx,n,d,_,_=struct.unpack('<5I',f.read(20))
            assert idx==i and n>6 and d<=114688
            body=f.read(n)
            key=body.startswith(b'\0\0\0\1\x40')
            if d:
                last=f.read(d)
                generation+=1
            aux=sei(generation,mask,last if d or key else b'') if any(mask) else b''
            assert len(aux)==extra
            packets.append((key,body,aux))
        assert not f.read()
    budget=25000000*3//8
    headroom=budget-sum(len(v)+len(a) for k,v,a in packets)
    assert headroom>=180*7
    q,r=divmod(headroom,180)
    for i,(key,body,aux) in enumerate(packets):
        pad=b'\0\0\0\1\x4c\1'+b'\xff'*(q+(i<r)-7)+b'\x80'
        yield key,body+pad+aux

if __name__=='__main__':
    for file in sys.argv[1:]:
        parts=list(assemble(file))
        assert sum(len(payload) for key,payload in parts)==9375000
        with Path(file).with_suffix('.loop').open('wb') as dest:
            for key,payload in parts:
                dest.write(struct.pack('<II',len(payload),key))
                dest.write(payload)
        print(file,len(parts),max(len(p) for _,p in parts))
