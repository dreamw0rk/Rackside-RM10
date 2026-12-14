"""Offline line-probe checks with synthetic timing records only."""

import unittest
from tempfile import TemporaryDirectory
from pathlib import Path
from unittest.mock import patch

import line_lab
from line_stats import parse, stats, csi


class Stats(unittest.TestCase):
    def setUp(self):
        root = TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.path = Path(root.name) / "events"
        self.data = """begin 2 576 448 7 1 2
f 1 0 1000000 8000000 9000000 15000000 17000000 18000000 0 0 0 0
b 1 26000000
f 2 1 18000000 25000000 26000000 35000000 34000000 36000000 0 0 0 0
b 2 44000000
end 0
"""

    def score(self, s):
        self.path.write_text(s)
        return stats(parse(self.path), trim=0)

    def test_bands(self):
        result = self.score(self.data)
        self.assertEqual(result["before_end"], 1)
        self.assertEqual(result["complete_ms"], [25.5, 26, 26])
        self.assertEqual(result["lead_ms"], [0.5, 2, 2])

    def test_incomplete(self):
        for s in [
            self.data.split("end")[0],
            self.data.replace("b 1 26000000", "b 3 26000000"),
            self.data.replace("end 0", "end 1"),
            self.data.replace("b 1 26000000", "b 1 14000000"),
        ]:
            with self.assertRaises(ValueError):
                self.score(s)

    def test_bad_buffer(self):
        for suffix in ("0 1 0", "0 0 1"):
            with self.assertRaisesRegex(ValueError, "Stale"):
                self.score(self.data.replace(" 0 0 0 0\n", " 0 " + suffix + "\n", 1))

    def test_status(self):
        first = "rm10-csi 1 100 200 101 110 2 1001000 0 0\n"
        second = "rm10-csi 2 100 200 250 260 0 0 2 1\n"
        self.assertEqual(csi(first + second)["any_post"], 1)
        self.assertEqual(csi(first + second)["any_pre"], 1)
        for s in (first, first + second + first, first.replace("101", "230") + second):
            with self.assertRaises(ValueError):
                csi(s)

    def test_restore_after_exception(self):
        root = self.path.parent
        names = dict(SINK=root / "sink", LOW=root / "low", WAIT=root / "line")
        for k, v in names.items():
            v.write_text("0 0 0 0" if k == "LOW" else "0")
        with patch.multiple(line_lab, **names), patch.object(line_lab, "idle"):
            with self.assertRaisesRegex(RuntimeError, "capture"):
                with line_lab.setup(576):
                    self.assertEqual(names["SINK"].read_text(), "1")
                    self.assertEqual(names["WAIT"].read_text(), "576")
                    raise RuntimeError("capture")
            self.assertTrue(line_lab.defaults())
