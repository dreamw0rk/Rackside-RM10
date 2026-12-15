"""Run with official RKNN-Toolkit2 2.5.0 for Linux x86_64 after train.py."""
from rknn.api import RKNN

net=RKNN()
def check(rc):
    if rc: raise RuntimeError(rc)
try:
    check(net.config(target_platform='rv1126b',mean_values=[[128]],std_values=[[64]],
                     optimization_level=2,quantized_dtype='w8a8'))
    check(net.load_onnx(model='text.onnx'))
    check(net.build(do_quantization=True,dataset='cal.txt'))
    check(net.export_rknn('text.rknn'))
finally:
    net.release()
