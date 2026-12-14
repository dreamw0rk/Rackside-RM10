"""No MPP required. Exercise HEVC length framing, timing and reassembly."""

import hashlib
from io import BytesIO
import unittest
from unittest.mock import patch

import pipe_receiver as pipe


def wire(data, flags, stamp=101):
    return pipe.HEADER.pack(len(data), stamp, pipe.GEOMETRY | flags) + data


au = b"\0\0\0\1\x26\1video"


class LocalTest(unittest.TestCase):
    def test_grouping_and_arrival(self):
        stream = BytesIO(
            wire(au, pipe.PREFIX) + wire(au, pipe.TAIL) + wire(au, pipe.KEY)
        )
        with patch.object(pipe.pattern, "now", side_effect=(110, 125, 140)):
            body, event = pipe.receive(stream)
            self.assertEqual(
                (body, event), (au * 2, (101, 110, 125, len(au), 2 * len(au)))
            )
            self.assertEqual(pipe.receive(stream), (au, (101, 140, 140, 0, len(au))))

    def test_reject_mismatched_frames(self):
        for data in (
            wire(au, pipe.TAIL),
            wire(au, pipe.KEY | pipe.PREFIX),
            wire(au, pipe.PREFIX) + wire(au, pipe.TAIL, 102),
            wire(au, pipe.PREFIX) + wire(au, 0),
            wire(b"invalid", 0),
            wire(au, 0)[:-1],
            wire(au, pipe.PREFIX),
        ):
            with self.assertRaises((EOFError, ValueError)):
                pipe.receive(BytesIO(data))

    def test_digest_includes_boundaries(self):
        a, b = hashlib.sha256(), hashlib.sha256()
        pipe.fingerprint(a, au * 2)
        pipe.fingerprint(b, au)
        pipe.fingerprint(b, au)
        self.assertNotEqual(a.digest(), b.digest())

    def test_steady_window(self):
        events, parts = [], []
        for i in range(6):
            s = i * 1000000
            events.append((s, s + 8000, s + 13000, 8000, 15000))
            parts.append((i, s, s + 7000, s + 12000, 8000, 15000, 8000))
        data = pipe.analyze("early", events, parts)
        self.assertEqual(data["measured"], 2)
        self.assertEqual(data["before_eoi"], 2)
        self.assertEqual(data["complete_ms"], [13.0, 13.0])
        with self.assertRaises(ValueError):
            pipe.analyze("join", events, parts)
        with self.assertRaises(ValueError):
            pipe.analyze("early", events[:-1], parts)
