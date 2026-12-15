"""Numeric-only replay checks and color-order fixtures."""

import tempfile
import unittest
from pathlib import Path

from bars import validate
from dma_report import analyze


class Fixture(unittest.TestCase):
    def test_samples(self):
        patches = [
            (16, 128, 128),
            (235, 127, 128),
            (62, 102, 239),
            (172, 41, 26),
            (31, 239, 118),
            (126, 127, 128),
        ]
        y, u, v = (
            b"".join(bytes([p[c]]) * (320 if c == 0 else 160) for p in patches)
            for c in range(3)
        )
        buf = y * 1080 + u * 540 + v * 540
        self.assertEqual(validate(buf, "rgb"), [list(p) for p in patches])
        with self.assertRaises(ValueError):
            validate(buf, "bgr")
        with self.assertRaises(ValueError):
            validate(buf[:-1], "rgb")


class Trace(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = root = Path(tmp.name)
        (root / "clock.txt").write_text("[1000000, -100, 500]\n[6000000, -100, 500]\n")
        (root / "x23.socket").write_text(
            "1 1000000 10000 0 0\n2 3000000 10000 0 0\n3 3500000 10000 0 0\n4 4000000 10000 0 0\n"
        )
        (root / "x23.tail").touch()
        (root / "x23.ingress").write_text("3000000 3008000\n3500000 3508000\n")
        (root / "build").mkdir()
        self.client = root / "build/x23-0-live.metal"
        self.client.write_text(
            "R 2 3012100 200\nB 2 3013000 1020\nD 2 3013100 1\nG 2 3014100 1\nR 3 3512100 80\nB 3 3513000 0\nD 3 3513100 0\nG 3 3514100 0\n"
        )
        self.metrics = root / "x23.metrics"
        self.metrics.write_text(
            "slots=6 completed=4 frames=4 updates=1 bytes=330 sequence_gaps=0 obscured=0 rejected=0\n"
        )

    def test_paired(self):
        result = analyze(self.root, "x23", "dma444", 1)
        self.assertEqual(result["G"]["latency_ms"], [14, 14, 14])
        self.assertEqual(result["enhanced"], 1)
        self.assertEqual(result["tile_pct"], 50)
        self.assertEqual(result["G"]["fps"], 2)

    def test_lost_completion(self):
        self.metrics.write_text(
            self.metrics.read_text().replace("completed=4", "completed=3")
        )
        with self.assertRaisesRegex(ValueError, "mismatched output"):
            analyze(self.root, "x23", "dma444", 1)

    def test_bad_tile(self):
        self.client.write_text(self.client.read_text().replace("1020", "1021"))
        with self.assertRaisesRegex(ValueError, "tile count"):
            analyze(self.root, "x23", "dma444", 1)
