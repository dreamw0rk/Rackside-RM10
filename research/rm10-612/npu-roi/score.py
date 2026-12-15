"""Offline scoring of fixture.c output only, with the panel.nv16 test pattern."""
from pathlib import Path
import json,struct,subprocess,sys
import numpy as np

def decode(video,crop=False):
    cmd=['ffmpeg','-v','error','-xerror','-f','hevc','-i','pipe:0']
    if crop: cmd+=['-vf','crop=1200:780:320:320']
    return np.frombuffer(subprocess.check_output(cmd+['-pix_fmt','nv12','-f','rawvideo','pipe:1'],input=video),np.uint8)

def score(file):
    src=np.fromfile('panel.nv16',dtype='u1').reshape(2,780,1200).astype('f')
    mask=(np.abs(src[1,:,448:744].reshape(780,148,2)-128).max(axis=2)>22).repeat(2,axis=1)
    assert mask.any()
    data,aux=bytearray(),bytearray()
    counts=[];inference=[]
    with open(file,'rb') as f:
        for i in range(180):
            idx,n,d,boxes,us=struct.unpack('<5I',f.read(20))
            assert idx==i and 6<=n<=6635520 and 0<=boxes<=8 and 0<=d<=3317760 and (d>0)==(i==130)
            data.extend(f.read(n))
            aux.extend(f.read(d))
            counts.append(boxes)
            if boxes:inference.append(us)
        assert not f.read(1)
    allpics=decode(data,True).reshape(180,1170,1200)
    correction=decode(aux).reshape(720,2304).astype('f')-128
    diff=correction.copy()
    diff[:480:1,::2]=correction[:480,:1152]
    diff[:480:1,1::2]=correction[:480,1152:]
    diff=diff[160:550,320:1520]
    values={'motion':[],'static':[]}
    for i in list(range(15,120))+list(range(131,180)):
        y,uv=allpics[i,:780].astype('f'),allpics[i,780:].astype('f')
        display=np.repeat(uv,2,axis=0)
        if i>=131:
            display[0::2]+=diff
            display[1::2]-=diff
        else:
            display[2::2]=(3*uv[1:]+uv[:-1])*.25
            display[1:-1:2]=(3*uv[:-1]+uv[1:])*.25
        delta=np.roll(np.stack((y,display.clip(0,255))),3*min(i,119),axis=1)-src
        mse=delta**2
        text=mse[:,:,448:744][:,mask].mean(axis=1)
        values['motion' if i<120 else 'static'].append([*text,mse[0,:,:448].mean(),mse[0,:,888:].mean()])
    result={k:dict(zip(['color_text_y','color_text_uv','left_text_y','texture_y'],np.sqrt(np.mean(v,axis=0)).round(5).tolist())) for k,v in values.items()}
    result.update(box_frames=int(np.count_nonzero(counts)),mean_boxes=float(np.mean(counts)),
                  approx_infer_ms=float(np.median(inference)/1000) if inference else None,
                  main_mbps=len(data)*8/3e6,detail_bytes=len(aux))
    return result

if __name__=='__main__':
    print(json.dumps({Path(k).stem:score(k) for k in sys.argv[1:]},indent=2))
