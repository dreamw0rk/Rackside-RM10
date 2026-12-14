"""Exercise the same C pipeline as the capture worker on a packed replay."""
import ctypes as c
from pathlib import Path


def library():
    c.CDLL("librockchip_mpp.so.1", mode=c.RTLD_GLOBAL)
    lib = c.CDLL(str(Path(__file__).with_name("pipeline.so")))
    ptr, num = c.c_void_p, c.c_int
    lib.hy_create.argtypes = [num, num]
    lib.hy_create.restype = ptr
    lib.hy_frame.argtypes = [ptr, ptr, c.c_size_t, num, num, c.c_uint64, num, ptr,
                             c.POINTER(num), c.POINTER(num)]
    lib.hy_frame.restype = num
    lib.hy_free.argtypes = [ptr]
    lib.hy_free.restype = None
    return lib


class Encoder:
    def __init__(self, lib, w, h):
        self.lib, self.w = lib, w
        self.buf = c.create_string_buffer(8 << 20)
        self.ctx = lib.hy_create(w, h)
        if not self.ctx:
            raise RuntimeError("Native pipeline unavailable")

    def encode(self, data, now, request=False, fd=-1):
        key, dma = c.c_int(), c.c_int()
        n = self.lib.hy_frame(self.ctx, data, len(data), self.w, fd, int(now*1e6),
                              request, self.buf, c.byref(key), c.byref(dma))
        if n < 0:
            raise RuntimeError("Native encode failed")
        if n:
            return {"key": bool(key.value), "data": self.buf[:n], "dma": bool(dma.value)}
        return None

    def close(self):
        if self.ctx:
            self.lib.hy_free(self.ctx)
            self.ctx = None


class DmaFrame:
    """ARM64 Linux test buffer. Fill once before timing and keep it immutable."""

    def __init__(self, frame):
        import fcntl
        import mmap
        import os
        import struct
        self.fd = -1
        self.map = None
        with open("/dev/dma_heap/system", "rb", buffering=0) as heap:
            # DMA_HEAP_IOCTL_ALLOC and DMA_BUF_IOCTL_SYNC from Linux UAPI.
            buf = struct.pack("QIIQ", len(frame), 0, os.O_RDWR | os.O_CLOEXEC, 0)
            result = fcntl.ioctl(heap, 0xc0184800, buf)
            self.fd = struct.unpack("QIIQ", result)[1]
        try:
            self.map = mmap.mmap(self.fd, len(frame))
            fcntl.ioctl(self.fd, 0x40086200, struct.pack("Q", 2))
            self.map[:] = frame
            fcntl.ioctl(self.fd, 0x40086200, struct.pack("Q", 6))
            self.data = (c.c_uint8 * len(frame)).from_buffer(self.map)
        except BaseException:
            self.close()
            raise

    def close(self):
        import os
        self.data = None
        if self.map is not None:
            self.map.close()
            self.map = None
        if self.fd >= 0:
            os.close(self.fd)
            self.fd = -1
