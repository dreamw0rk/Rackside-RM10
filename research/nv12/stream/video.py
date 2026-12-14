"""ctypes adapter for the single-frame Rockchip MPP encoder."""
import ctypes as c
from pathlib import Path

if __package__:
    from . import nvt
else:
    import nvt


class Video:
    def __init__(self, w, h, fmt, kbps, gop):
        self.size = w*h*3//2
        c.CDLL("librockchip_mpp.so.1", mode=c.RTLD_GLOBAL)
        self.lib = c.CDLL(str(Path(__file__).with_name("venc.so").resolve()))
        ptr, num, size = c.c_void_p, c.c_int, c.c_size_t
        self.lib.ve_create.argtypes = [num]*5
        self.lib.ve_create.restype = ptr
        self.lib.ve_frame.argtypes = [ptr, ptr, size, ptr, size, num]
        self.lib.ve_frame.restype = num
        self.lib.ve_free.argtypes = [ptr]
        self.lib.ve_free.restype = None
        self.buf = c.create_string_buffer(8 << 20)
        self.ctx = self.lib.ve_create(w, h, fmt, kbps, gop)
        nvt.check(self.ctx, "Cannot start MPP")

    def encode(self, frame, pts, key=False):
        n = self.lib.ve_frame(self.ctx, frame, len(frame), self.buf, len(self.buf), int(key))
        nvt.check(0 < n <= len(self.buf), "MPP returned no complete access unit")
        return self.buf[:n]

    def close(self):
        if self.ctx:
            self.lib.ve_free(self.ctx)
            self.ctx = None
