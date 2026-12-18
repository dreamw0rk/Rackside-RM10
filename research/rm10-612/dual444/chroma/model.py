"""Build an RV1126B INT8 2x2 RGB chroma transform. No training images required."""
import sys
from pathlib import Path
import numpy as np
import onnx
from onnx import helper as H, TensorProto as T, numpy_helper as N
from rknn.api import RKNN

height = int(sys.argv[1])
assert height in (1440, 720, 480, 240, 120)
w = 2304
u = np.array([-26, -87, 112],np.float32)/256
v = np.array([112, -102, -10],np.float32)/256
# Match the linear part of the HEVC detail signal. The NEON
# reference rounds between operations, so verification checks actual errors.
weights = np.zeros((6,3,2,2),np.float32)
for i,c in enumerate((u,v)):
    for row in (0,1):
        weights[row*2+i,:,row,0]=c/2
        weights[row*2+i,:,row,1]=-c/2
    weights[i+4,:,0,:]=c[:,None]/4
    weights[i+4,:,1,:]=-c[:,None]/4
def spec(name, dims):
    return H.make_tensor_value_info(name,T.FLOAT,dims)
graph=H.make_graph([H.make_node("Conv", ["rgb","w"],["delta"],strides=[2,2],kernel_shape=[2,2])],
    "rgb-haar",[spec("rgb",[1,3,height,w])],[spec("delta",[1,6,height//2,w//2])],[N.from_array(weights,"w")])
m=H.make_model(graph,opset_imports=[H.make_opsetid("",13)],ir_version=8)
onnx.checker.check_model(m)
onnx.save(m,"delta.onnx")
tile=np.arange(4096,dtype=np.uint16)
pixels=(((tile[:,None]>>np.arange(12))&1)*255).astype(np.uint8).reshape(-1,2,2,3)
x=np.resize(pixels,(height//2,w//2,2,2,3)).transpose(0,2,1,3,4).reshape(1,height,w,3)
np.save('bars.npy',x.transpose(0,3,1,2))
np.save('random.npy',np.random.default_rng(152).integers(0,256,x.transpose(0,3,1,2).shape,dtype=np.uint8))
Path("cal.txt").write_text("bars.npy\nrandom.npy\n")
def check(rc):
    if rc: raise RuntimeError(rc)
r=RKNN()
try:
    check(r.config(target_platform='rv1126b',mean_values=[[0,0,0]],std_values=[[1,1,1]],
                   optimization_level=2,quantized_dtype='w8a8'))
    check(r.load_onnx(model='delta.onnx'))
    check(r.build(do_quantization=True,dataset='cal.txt'))
    check(r.export_rknn(f'delta-{height}.rknn'))
    if len(sys.argv)>2:
        check(r.init_runtime())
        for name in ('bars','random'):
            x=np.load(name+'.npy').transpose(0,2,3,1).copy()
            y=r.inference(inputs=[x],data_format=['nhwc'])[0]
            if y.shape[1]==6:y=y.transpose(0,2,3,1)
            z=x.astype(np.int32)
            c=(z@np.stack([u,v],axis=1)*256+128)//256
            hor=(c[:,:,::2]-c[:,:,1::2])//2
            avg=(c[:,:,::2]+c[:,:,1::2]+1)//2
            ref=np.concatenate([hor[:,::2],hor[:,1::2],(avg[:,::2]-avg[:,1::2])//2],axis=3)
            err=np.rint(y)-ref
            print('delta', name, y.shape,y.min(),y.max(),np.mean(err**2)**.5,abs(err).max())
finally:
    r.release()
