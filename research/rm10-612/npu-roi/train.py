"""Build a synthetic-only 32px text occupancy classifier. Run in an empty build directory."""
from pathlib import Path
import random
import numpy as np
from PIL import Image, ImageDraw, ImageFont
import torch
from torch import nn

def screens(count,seed):
    rng=random.Random(seed)
    gen=np.random.default_rng(seed)
    root=Path('/System/Library/Fonts/Supplemental')
    faces=[ImageFont.truetype(str(root/(f+'.ttf')),s)
           for f in ['Arial','Verdana','Courier New','Tahoma','Arial Bold'] for s in range(10,23,2)]
    x,y=[],[]
    for _ in range(count):
        bg=rng.randrange(16,236)
        im=Image.new('L',(384,256),bg)
        mask=Image.new('L',im.size)
        d=ImageDraw.Draw(im)
        for _ in range(rng.randrange(9)):
            u,v=rng.randrange(384),rng.randrange(256)
            w,h=rng.randrange(10,256),rng.randrange(10,150)
            if rng.random()<.35:
                noise=gen.normal(bg,rng.uniform(8,85),(h,w)).clip(16,235).astype('uint8')
                im.paste(Image.fromarray(noise),(u,v))
            else:
                d.rectangle((u,v,u+w,v+h),outline=rng.randrange(16,236),width=rng.randrange(1,4))
        for _ in range(rng.randrange(1,6)):
            font=rng.choice(faces)
            u,v=rng.randrange(-65,330),rng.randrange(-10,246)
            color=rng.randrange(16,236)
            if abs(bg-color)<40: color=225 if bg<120 else 20
            for _ in range(rng.randrange(1,5)):
                line=''.join(rng.choices('abcxyzMSWKQpAZ  /45600|_{}:.ЖИдпсфйБ',k=rng.randrange(4,33)))
                d.text((u,v),line,fill=color,font=font)
                ImageDraw.Draw(mask).text((u,v),line,fill=255,font=font)
                v+=font.size+4
        a=np.asarray(im,dtype=np.uint16).reshape(128,2,192,2)
        x.append(((a.sum((1,3))+2)//4).astype('uint8'))
        y.append(np.asarray(mask).reshape(8,32,12,32).mean((1,3))>7)
    return torch.tensor(np.stack(x))[:,None],torch.tensor(np.stack(y))[:,None].float()

def train():
    torch.set_num_threads(5)
    torch.manual_seed(314)
    x,y=screens(1792,2304)
    a,b=screens(128,1701)
    model=nn.Sequential(nn.Conv2d(1,16,4,4),nn.BatchNorm2d(16),nn.ReLU(),
                        nn.Conv2d(16,24,3,2,1),nn.BatchNorm2d(24),nn.ReLU(),
                        nn.Conv2d(24,24,3,2,1),nn.BatchNorm2d(24),nn.ReLU(),
                        nn.Conv2d(24,16,3,1,1),nn.BatchNorm2d(16),nn.ReLU(),
                        nn.Conv2d(16,1,1))
    opt=torch.optim.AdamW(model.parameters(),lr=.004)
    loss=nn.BCEWithLogitsLoss()
    for epoch in range(12):
        model.train()
        for i in torch.randperm(len(x)).split(32):
            opt.zero_grad()
            err=loss(model((x[i].float()-128)/64),y[i])
            err.backward()
            opt.step()
        model.eval()
        with torch.no_grad():
            pred=model((a.float()-128)/64)>0
            tp=(pred*b).sum()
            print(epoch,float(tp/pred.sum()),float(tp/b.sum()),flush=True)
    torch.onnx.export(model,torch.zeros(1,1,720,1152),'text.onnx',opset_version=13,
                      input_names=['gray'],output_names=['logits'],dynamo=False)
    names=[]
    for i in range(12):
        tile=np.tile(a[i,0].numpy(),(6,6))[:720]
        names.append('cal-%02d.npy'%i)
        np.save(names[-1],tile[None,None,:,:])
    Path('cal.txt').write_text('\n'.join(names)+'\n')

if __name__=='__main__':
    train()
