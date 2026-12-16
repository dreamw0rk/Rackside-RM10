"""Real VideoToolbox, Metal and masked presenter, synthetic input only."""
from pathlib import Path
import os,re,struct,subprocess as sp,sys,time
from concurrent.futures import ThreadPoolExecutor
from threading import Event

def probe(exe,width,height,fps):
    raw=sp.check_output(['ffmpeg','-loglevel','error','-f','lavfi','-i',
        f'color=c=gray:s={width}x{height}:r=60','-frames:v','120','-c:v','hevc_videotoolbox',
        '-bf','0','-g','150','-bsf:v','hevc_metadata=aud=insert','-f','hevc','pipe:1'])
    nals=[b'\0\0\0\1'+a for a in re.split(b'\0\0\0?\1',raw) if a]
    ps=[(k,next(a for a in nals if a[4]>>1==n)) for k,n in [(3,32),(1,33),(2,34)]]
    au=[]
    for a in nals:
        if a[4]>>1==35: au.append(bytearray())
        if a[4]>>1<32: au[-1]+=a
    assert len(au)==120
    with ThreadPoolExecutor(1) as pool,sp.Popen([exe,'--rm10-pipe'],stdin=sp.PIPE,stdout=sp.PIPE,
        env=dict(os.environ,RM10_TEST_FPS=str(fps),RM10_INDICATOR='1')) as app:
        ready=Event()
        def collect():
            out={}
            for line in app.stdout:
                if not line.startswith(b'RM10 '): continue
                _,k,n,t,v=line.split()
                out.setdefault(k,[]).append((int(n),int(v)))
                if k==b'G':ready.set()
            return out
        work=pool.submit(collect)
        app.stdin.write(struct.pack('<III',0x524d3130,4,0))
        for n,data in enumerate(au,1):
            key=int(16<=data[4]>>1<=23)
            pieces=(ps if key else [])+[(0,data)]
            app.stdin.write(struct.pack('<5I',n,key,n*1000//60,len(pieces),sum(len(v) for _,v in pieces)))
            for k,v in pieces:app.stdin.write(struct.pack('<II',k,len(v))+v)
            app.stdin.flush()
            if n==1 and not ready.wait(5):app.kill();raise TimeoutError('no initial frame')
            time.sleep(.017)
        app.stdin.close()
        assert app.wait(timeout=10)==0
        result=work.result()
    assert result[b'L']==[(0,width<<16|height)]
    assert len(result[b'D'])==120
    expected=set(range(1,121,60//fps))
    actual={n for n,_ in result[b'G']}
    assert actual<=expected and len(actual)>=len(expected)-2 and not any(v for _,v in result[b'G'])
    assert all(bool(v&8)==(width==2304) for n,v in result[b'M'])
    print(f'{width}x{height} · {fps} fps · decoded 120 · GPU {len(actual)}/{len(expected)}',flush=True)

if __name__=='__main__':
    for w,h,fps in [(1920,1080,30),(1920,1200,20),(2560,1440,15),(2304,1440,60)]:
        probe(Path(sys.argv[1]),w,h,fps)
