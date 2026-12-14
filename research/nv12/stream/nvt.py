"""Lossless NV12 deltas over an ordered byte stream. No network listeners."""
import ctypes as c
import struct
import zlib
from pathlib import Path

# magic, flags, tile, w, h, changed, copies, sequence, body length, wire length,
# presentation time in microseconds, CRC of reconstructed NV12, header+body CRC.
HEADER = struct.Struct("<4sBBHHHHIIIQII")
MAX_PACKET = 13 << 20


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def read_exact(f, size):
    buf = f.read(size)
    if len(buf) != size:
        raise EOFError("Truncated video packet")
    return buf


def packets(f):
    """EOF between packets is a clean disconnect. A new connection needs a key."""
    while True:
        header = f.read(HEADER.size)
        if not header:
            return
        check(len(header) == HEADER.size, "Short NVT header")
        n = HEADER.unpack(header)[9]
        check(0 < n <= MAX_PACKET, "Invalid body length")
        yield header + read_exact(f, n)


def library(path):
    lib = c.CDLL(str(Path(path).resolve()))
    ptr, num, size = c.c_void_p, c.c_int, c.c_size_t
    for function, result, args in [
        (lib.nt_create, ptr, [num, num, num]),
        (lib.nt_free, None, [ptr]),
        (lib.nt_bound, size, [ptr]),
        (lib.nt_encode, num, [ptr, ptr, ptr, ptr, c.POINTER(num)]),
        (lib.nt_decode, num, [ptr, ptr, size, ptr, ptr, num, num, num]),
    ]:
        function.argtypes, function.restype = args, result
    lib.nt_has_crc.argtypes = []
    lib.nt_has_crc.restype = c.c_int
    if lib.nt_has_crc():
        lib.nt_crc.argtypes = [ptr, size]
        lib.nt_crc.restype = c.c_uint32
        lib.checksum = lambda frame: lib.nt_crc(frame, len(frame))
    else:
        lib.checksum = zlib.crc32
    return lib


class Codec:
    def __init__(self, lib, width, height, tile):
        check(2 <= width <= 3840 and 2 <= height <= 2160 and (width | height) % 2 == 0,
              "Invalid dimensions")
        check(tile in (16, 32, 64), "Unsupported tile size")
        self.lib, self.geometry = lib, (width, height, tile)
        self.size = width * height * 3 // 2
        self.ctx = lib.nt_create(width, height, tile)
        if not self.ctx:
            raise MemoryError("Cannot create tile codec")
        self.tmp = c.create_string_buffer(max(self.size, lib.nt_bound(self.ctx)))
        self.prev, self.seq = None, 0

    def close(self):
        if self.ctx:
            self.lib.nt_free(self.ctx)
            self.ctx = self.prev = None

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


class Sender(Codec):
    def encode(self, frame, pts, key=False):
        check(self.ctx and isinstance(frame, bytes) and len(frame) == self.size, "Bad NV12 buffer")
        check(0 <= pts < 1 << 64, "Invalid timestamp")
        key = key or self.prev is None or self.seq == 0xffffffff
        counts = (c.c_int * 3)()
        n = self.lib.nt_encode(self.ctx, frame, None if key else self.prev, self.tmp, counts)
        check(0 <= n <= MAX_PACKET, "Tile compression failed")
        if n == 0:
            return b""
        data = self.tmp[:n]
        w, h, t = self.geometry
        self.seq = 1 if key else self.seq+1
        prefix = HEADER.pack(b"NVT3", key, t, w, h, counts[0], counts[1], self.seq,
                             counts[2], n, pts, self.lib.checksum(frame), 0)[:-4]
        self.prev = frame
        return prefix + struct.pack("<I", zlib.crc32(data, zlib.crc32(prefix))) + data


def inspect(packet):
    check(len(packet) >= HEADER.size, "Truncated header")
    magic, key, t, w, h, count, copies, seq, length, n, pts, raw_crc, crc = HEADER.unpack_from(packet)
    check(magic == b"NVT3" and key in (0, 1) and 0 < n <= MAX_PACKET and
          len(packet) == HEADER.size+n, "Invalid NVT packet")
    body = packet[HEADER.size:]
    check(zlib.crc32(body, zlib.crc32(packet[:HEADER.size-4])) == crc, "Damaged packet")
    return (w, h, t), key, seq, count, copies, length, pts, raw_crc, body


class Receiver(Codec):
    def decode(self, packet):
        geometry, key, seq, count, copies, length, pts, crc, body = inspect(packet)
        check(self.ctx and self.geometry == geometry, "Geometry changed, restart on a key")
        check((key and seq == 1) or (not key and self.prev is not None and seq == self.seq+1),
              "Missing reference, reconnect for a key")
        ok = self.lib.nt_decode(self.ctx, body, len(body), None if key else self.prev,
                                self.tmp, count, copies, length)
        check(ok == 0, "Invalid tile payload")
        frame = self.tmp[:self.size]
        check(zlib.crc32(frame) == crc, "Incorrect reference or frame CRC")
        self.prev, self.seq = frame, seq
        return pts, frame


def receive(lib, stream):
    """Yield (geometry, pts, packed bytes) for each changed frame."""
    dec = None
    try:
        for packet in packets(stream):
            geometry, key, *_ = inspect(packet)
            if dec is None or geometry != dec.geometry:
                check(key, "Missing geometry key")
                if dec:
                    dec.close()
                dec = Receiver(lib, *geometry)
            yield geometry, *dec.decode(packet)
    finally:
        if dec:
            dec.close()
