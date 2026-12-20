"""No device access. Validate split-prefix reconstruction and resync."""

from pathlib import Path
import struct
import sys
import types
import unittest
from unittest.mock import patch, Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import source
from test_bridge import FakeSink, frame


def fixture(seq, key=False):
    f = frame(seq, key)
    f.update(width=2304, height=1440, encode_begin_ts=99.99 if seq != 1 else 99.989)
    return f


class LiveParts(unittest.TestCase):
    def exercise(self, middle, data=b"hevc"):
        sink = FakeSink([fixture(1, True), middle, fixture(3, True)])
        module = types.SimpleNamespace(Memsink=lambda *a, **k: sink)
        peer = Mock()
        peer.recv.side_effect = [
            struct.pack("<Q", 99989000) + b"stale",
            struct.pack("<Q", 99989001),
            struct.pack("<Q", 99990000) + data,
            TimeoutError(),
        ]
        with (
            patch.dict(sys.modules, ustreamer=module),
            patch.object(source, "refresh_lease"),
            patch.object(source.time, "monotonic", return_value=100),
            patch.object(source.time, "monotonic_ns", return_value=100000000000),
            patch.object(source.os, "read", return_value=b""),
        ):
            flow = source.read_sink(peer)
            self.assertEqual(next(flow)[2], 5)
            first = next(flow)
            last = next(flow)
            self.assertEqual(first[2], 0x84)
            self.assertEqual(last[2], 0x44)
            self.assertEqual(first[1], last[1])
            self.assertEqual(next(flow)[2], 5)
            flow.close()
            self.assertEqual(sink.requests, [True, False, not last[0]])
            return first[0], last[0]

    def test_same_au(self):
        self.assertEqual(b"".join(self.exercise(fixture(2))), b"hevc\x02")

    def test_wrong_prefix(self):
        self.assertFalse(self.exercise(fixture(2), b"bad")[1])

    def test_wrong_timestamp(self):
        self.assertFalse(self.exercise(dict(fixture(2), encode_begin_ts=99.989))[1])

    def test_lost_or_skipped_tail(self):
        for middle in [
            None,
            fixture(4),
            fixture(2, True),
            dict(fixture(2), online=False),
        ]:
            self.assertFalse(self.exercise(middle)[1])

    def test_disabled_on_stock(self):
        with (
            patch.object(
                source.os,
                "uname",
                return_value=types.SimpleNamespace(release="6.1.172"),
            ),
            patch.object(source, "leased_frames", return_value=iter([])) as live,
            patch.object(source.socket, "socket") as sock,
        ):
            self.assertEqual(list(source.frames()), [])
            live.assert_called_once_with()
            sock.assert_not_called()
