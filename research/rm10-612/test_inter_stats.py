"""Negative checks for inter coding and gate telemetry. No board or FFmpeg needed."""

import io
from unittest import TestCase

from check_inter import fragment
from inter_stats import check_gate, check_gop


class InterTrace(TestCase):
    def test_gate(self):
        self.assertEqual(check_gate((17, 16, 15, 0), 16)["lower"], 16)
        for values in (
            (17, 16, 15, 1),
            (19, 16, 15, 0),
            (16, 15, 15, 0),
            (16, 16, 0, 0),
            (16, 16, 17, 0),
        ):
            with self.assertRaises(ValueError):
                check_gate(values, 16)

    def test_period(self):
        t = dict.fromkeys(range(3, 65))
        u = {seq: [int((seq - 3) % 60 == 0)] for seq in t}
        check_gop(t, u)
        del u[64]
        check_gop(t, u)
        u[63] = [0]
        with self.assertRaises(ValueError):
            check_gop(t, u)
        u[63] = [1]
        del u[60]
        with self.assertRaises(ValueError):
            check_gop(t, u)

    def test_parse(self):
        f = io.BytesIO(b"\x01\x00\x00\x00x")
        self.assertEqual(fragment(f), b"x")
        self.assertIsNone(fragment(f, True))
        for raw in (b"", b"\xff", b"\0" * 4, b"\xff" * 4, b"\2\0\0\0x"):
            with self.assertRaises(ValueError):
                fragment(io.BytesIO(raw))
