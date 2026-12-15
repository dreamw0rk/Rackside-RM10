"""Mixed panel, nominal 60 fps. Count both the base HEVC and escaped SEI bytes."""
import json
from pathlib import Path
import struct
import sys
import numpy as np
from score import decode

def score_grid(name):
    src=np.fromfile('panel.nv16','u1').reshape(2,780,1200).astype('f')
    glyph=(np.abs(src[1,:,448:744].reshape(780,148,2)-128).max(axis=2)>22).repeat(2,axis=1)
    base,aux=bytearray(),bytearray()
    masks=[]; timing=[]; updates=[]; sizes=[]; boxes=0
    with open(name,'rb') as f:
        # librga prints its version on first load, before the synthetic record.
        if f.read(8)==b'rga_api ':
            if f.readline(64)!=b'version 1.10.6_[3]\n': raise ValueError("unexpected RGA header")
        else:
            f.seek(0)
        for j in range(180):
            us,extra=struct.unpack('<II',f.read(8))
            mask=np.unpackbits(np.frombuffer(f.read(203),dtype='u1'),bitorder='little')[:1620]
            idx,n,d,num,delay=struct.unpack('<5I',f.read(20))
            assert idx==j and 0<=num<=8 and 6<=n<=6635520 and d<=114688
            assert bool(mask.any())==bool(extra) and us<1000000 and extra<=180224
            if d: updates.append(j)
            masks.append(mask.reshape(45,36))
            timing.append(us/1000)
            boxes+=int(num>0)
            sizes.append(n+extra)
            base.extend(f.read(n))
            aux.extend(f.read(d))
        assert not f.read()
    # Compare decoded base Y and UV exactly, with the same per-tile safety
    # check as the Metal client. Include pixels outside the cropped panel.
    full=decode(base).reshape(180,2160,2304)
    main=np.concatenate([full[:,320:1100,320:1520],full[:,1600:1990,320:1520]],axis=1)
    for i in range(1,180):
        y=(full[i,:1440]!=full[i-1,:1440]).reshape(45,32,36,64).any(axis=(1,3))
        c=(full[i,1440:]!=full[i-1,1440:]).reshape(45,16,36,64).any(axis=(1,3))
        masks[i][y|c]=0
    masks[0][:]=0
    del full
    main=main.astype('f')
    side=decode(aux).reshape(len(updates),720,2304).astype('f')-128
    corr=side.copy()
    corr[:,:480,::2]=side[:,:480,:1152]
    corr[:,:480,1::2]=side[:,:480,1152:]
    values={'fixed':[], 'scroll':[], 'settled':[]}
    used=[]
    for i in list(range(20,120))+list(range(145,180)):
        y,uv=main[i,:780],main[i,780:]
        # Same nearest chroma for uncorrected tiles as the Metal shader.
        display=uv.repeat(2,axis=0)
        valid=masks[i].repeat(32,axis=0).repeat(64,axis=1)[320:1100,320:1520].astype(bool)
        # Charge each changed generation a full frame for async VT decode.
        if i in updates:valid[:]=False
        if valid.any():
            k=sum(j<=i for j in updates)-1
            assert k>=0
            diff=corr[k,160:550,320:1520]
            display[::2]+=diff*valid[::2]
            display[1::2]-=diff*valid[1::2]
        dst=np.stack((y,display.clip(0,255)))
        dst[:,390:]=np.roll(dst[:,390:],3*min(i,119),axis=1)
        err=(dst-src)**2
        if i<120: used.append(valid[:352,448:744].mean())
        for label,a,b in ([('fixed',0,352),('scroll',390,780)] if i<120 else [('settled',0,780)]):
            text=err[:,a:b,448:744][:,glyph[a:b]].mean(axis=1)
            values[label].append([*text,err[0,a:b,:448].mean(),err[0,a:b,888:].mean()])
    data={k:dict(zip(('glyph_y','glyph_uv','left_y','texture_y'),
        np.sqrt(np.mean(v,axis=0)).tolist())) for k,v in values.items()}
    data.update(payload_mbps=sum(sizes)*8/3e6,main_mbps=len(base)*8/3e6,
        overhead_bytes=sum(sizes)-len(base),side_updates=updates,roi_frames=boxes,
        fixed_coverage=float(np.mean(used)),submit_to_ready_ms=np.percentile(timing,[50,95,99]).tolist())
    return data

if __name__=='__main__':
    print(json.dumps({Path(p).stem:score_grid(p) for p in sys.argv[1:]},indent=2))
