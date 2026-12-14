import io
from pathlib import Path
import random
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import board
import nvt


LIB = nvt.library(Path(__file__).resolve().parent/"build/tiles.dylib")


class StreamTests(unittest.TestCase):
    def pair(self, w=66, h=34, tile=32):
        sender = self.enterContext(nvt.Sender(LIB, w, h, tile))
        return sender, self.enterContext(nvt.Receiver(LIB, w, h, tile))

    def test_odd_and_overlarge_dimensions_rejected(self):
        for w, h, t in [(63,32,16), (0,2,32), (3842,2160,64), (16,16,8)]:
            with self.assertRaises(ValueError):
                nvt.Sender(LIB, w, h, t)

    def test_clipped_and_uv_only(self):
        for tile in (16,32,64):
            s, r = self.pair(tile=tile)
            a = bytes(s.size)
            self.assertEqual(r.decode(s.encode(a,0)), (0,a))
            self.assertEqual(s.encode(a,1), b'')
            for i in [66*34-1, 66*34, s.size-2, s.size-1, 0]:
                a = a[:i]+b'\x01'+a[i+1:]
                payload = s.encode(a,2)
                self.assertEqual(nvt.inspect(payload)[3], 1)
                self.assertEqual(r.decode(payload), (2,a))

    def test_corruption_and_recovery(self):
        s, r = self.pair()
        a, b, c = [bytes([i])*s.size for i in range(3)]
        key, first, second = s.encode(a,0), s.encode(b,1), s.encode(c,2)
        r.decode(key)
        for msg in [first[:-1], first[:-1]+bytes([first[-1]^1]), second]:
            with self.assertRaises(ValueError):
                r.decode(msg)
            self.assertEqual(r.prev, a)
        self.assertEqual(r.decode(first)[1], b)
        with self.assertRaises(ValueError):
            r.decode(first)
        self.assertEqual(r.decode(s.encode(c,3,key=True)), (3,c))

    def test_wrong_reference_crc(self):
        s, r = self.pair()
        a = bytes(s.size)
        r.decode(s.encode(a,0))
        r.prev = b'\x10'+a[1:]
        with self.assertRaisesRegex(ValueError, "frame CRC"):
            r.decode(s.encode(a[:-1]+b'\x01',1))

    def test_motion(self):
        # Wrap inside each plane. Include odd offsets with either UV rounding.
        w, h = 320, 288
        s, r = self.pair(w,h)
        a = random.Random(123).randbytes(s.size)
        for dx, dy in [(14,6), (-9,7), (11,-3), (64,-64), (-64,64), (0,9)]:
            r.decode(s.encode(a,0,key=True))
            out = bytearray()
            for start, height, u, v in [(0,h,dx,dy), (w*h,h//2,dx//2*2,(dy+1)//2)]:
                for y in range(height):
                    i = start+(y+v)%height*w
                    row = a[i:i+w]
                    out.extend(row[u:]+row[:u])
            out[-1] ^= 1
            packet = s.encode(bytes(out),1)
            self.assertGreater(nvt.inspect(packet)[4], 0)
            self.assertEqual(r.decode(packet)[1], bytes(out))

    def test_resize_and_truncation(self):
        a, _ = self.pair()
        b, _ = self.pair(2,2,16)
        blob = a.encode(bytes(a.size),0) + b.encode(bytes(b.size),1)
        self.assertEqual([x[0] for x in nvt.receive(LIB,io.BytesIO(blob))],
                         [a.geometry,b.geometry])
        with self.assertRaises(EOFError):
            list(nvt.receive(LIB, io.BytesIO(blob[:-1])))
        with self.assertRaises(ValueError):
            list(nvt.packets(io.BytesIO(blob[:7])))

    def test_random_roundtrips(self):
        rng = random.Random(52)
        for _ in range(20):
            s,r = self.pair(2*rng.randint(1,160),2*rng.randint(1,160),rng.choice([16,32,64]))
            for i in range(4):
                frame = rng.randbytes(s.size)
                self.assertEqual(r.decode(s.encode(frame,i)), (i,frame))

    def test_dispatch(self):
        args = SimpleNamespace(codec="match", live=True)
        with patch.object(board, "matched") as runner:
            board.main(args)
            runner.assert_called_once_with(args)
            args.live = False
            with self.assertRaises(ValueError):
                board.main(args)


if __name__ == "__main__":
    unittest.main()
