"""No network or hardware required."""

import asyncio
import inspect
import struct
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import deploy
import demand
import source


class FakeSink:
    def __init__(self, frames):
        self.frames = iter(frames)
        self.requests = []

    def __enter__(self):
        return self

    def __exit__(self, *args):
        pass

    def wait_frame(self, key_required):
        self.requests.append(key_required)
        return next(self.frames)


def frame(n, key=False, kind=b"H", age=0):
    return dict(
        data=struct.pack("<IB", n, 1) + kind + b"hevc" + bytes([n % 256]),
        online=True,
        key=key,
        width=1920,
        height=1080,
        encode_begin_ts=99.98,
        encode_end_ts=100 - age,
    )


class Tests(unittest.TestCase):
    def read(self, seq, want):
        sink = FakeSink(seq)
        module = types.SimpleNamespace(Memsink=lambda *a, **k: sink)
        with (
            patch.dict(sys.modules, ustreamer=module),
            patch.object(source.Path, "touch"),
            patch.object(source.time, "monotonic", return_value=100),
            patch.object(source.os, "read", return_value=b""),
        ):
            it = source.read_sink()
            for i in want:
                au, stamp, _, dma = next(it)
                self.assertEqual((au, stamp, dma), (b"hevc" + bytes([i]), 99980000, 1))
            it.close()
        return sink.requests

    def test_drop_until_key(self):
        seq = [
            frame(1),
            frame(2, True, b"N"),
            frame(3, True, age=0.1),
            frame(4, True),
            frame(5),
        ]
        self.assertEqual(self.read(seq, [4, 5]), [True, True, True, True, False])

    def test_broken_reference(self):
        seq = [frame(1, True), frame(3), frame(4), frame(5, True)]
        self.assertEqual(self.read(seq, [1, 5]), [True, False, True, True])

    def test_serial_wrap(self):
        self.assertEqual(
            self.read([frame(2**32 - 1, True), frame(0)], [255, 0]), [True, False]
        )

    def test_remote_is_standalone(self):
        # The deployer sends this single function to python -I over stdin.
        namespace = {}
        with (
            patch.object(source.sys, "argv", ["x", "status"]),
            patch.dict(
                source.os.environ, SSH_CONNECTION="192.168.0.2 1234 192.168.0.1 22"
            ),
            patch("pwd.getpwnam"),
            patch("subprocess.run") as run,
            patch("builtins.print"),
        ):
            exec(inspect.getsource(deploy.remote), namespace)
            namespace["remote"]()
            self.assertEqual(run.call_count, 5)
            for call in run.call_args_list:
                self.assertEqual(call.args[0][:2], ("systemctl", "is-active"))


class MouseTests(unittest.IsolatedAsyncioTestCase):
    def test_edges(self):
        m = demand.Pointer()
        self.assertEqual(m.handle(1, 0, 0, 1919, 1079), [bytes.fromhex("0380008000")])
        self.assertEqual(
            m.handle(1, 1919, 1079, 1919, 1079), [bytes.fromhex("037fff7fff")]
        )
        self.assertEqual(m.handle(1, 1300, 2400, 0, 1079), [])
        self.assertEqual(m.handle(1, 200, 100, 400, 200), [bytes.fromhex("0300000000")])
        self.assertEqual(m.handle(2, -3000, 2000, 0, 0), [bytes.fromhex("0380007fff")])
        self.assertEqual(m.handle(2, 0, 0, 0, 0), [])

    def test_native_relative(self):
        m = demand.Pointer(False)
        packet = m.handle(2, 600, -205, 0, 0)[0]
        self.assertEqual(packet[:2], bytes([4, 0]))
        pairs = list(struct.iter_unpack(">bb", packet[2:]))
        self.assertEqual([sum(axis) for axis in zip(*pairs)], [600, -205])
        self.assertEqual(m.handle(1, 300, 400, 1919, 1079), [])
        self.assertEqual(m.handle(1, 305, 399, 1919, 1079), [bytes.fromhex("040005ff")])
        m.set_mode(True)
        self.assertEqual(m.handle(2, 1, 0, 0, 0)[0][0], 3)

    def test_wheel(self):
        m = demand.Pointer()
        for i in range(3):
            self.assertEqual(m.handle(4, -30, 30, 0, 0), [])
        self.assertEqual(m.handle(4, -30, 30, 0, 0), [bytes.fromhex("0500ff01")])
        self.assertEqual(m.handle(4, 0, -240, 0, 0), [bytes.fromhex("050000fe")])

    def test_allowlist(self):
        m = demand.Pointer()
        for key in (0, 1, 15, 0x10F, 0x115, 0x118, 0x7FFF):
            self.assertEqual(m.handle(3, key, 1, 0, 0), [])
        for key in range(0x110, 0x115):
            self.assertEqual(
                m.handle(3, key, 1, 0, 0), [struct.pack(">BBH", 2, 129, key)]
            )
            self.assertEqual(m.handle(3, key, 1, 0, 0), [])
            self.assertEqual(
                m.handle(3, key, 0, 0, 0), [struct.pack(">BBH", 2, 128, key)]
            )
        self.assertFalse(m.release())

    async def test_drag_disconnect(self):
        class MockKVMD:
            closed = False
            reports = []

            async def send_bytes(self, b):
                self.reports.append(b)

        reader = asyncio.StreamReader()
        for fields in [
            (0, 0, 0, 0, 0),
            (1, 0, 0, 1919, 1079),
            (3, 272, 1, 0, 0),
            (2, 12, 5, 0, 0),
        ]:
            reader.feed_data(demand.EVENT.pack(*fields))
        reader.feed_data(b"x")
        reader.feed_eof()
        with self.assertRaises(asyncio.IncompleteReadError):
            await demand.forward(reader, MockKVMD(), demand.Pointer())
        self.assertEqual([s[0] for s in MockKVMD.reports], [3, 2, 3, 2])
        self.assertEqual(MockKVMD.reports[-1], bytes.fromhex("02800110"))


if __name__ == "__main__":
    unittest.main()
