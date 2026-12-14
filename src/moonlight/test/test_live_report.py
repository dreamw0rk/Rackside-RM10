"""Exercise the live scorer with numeric one-boot traces only."""

from pathlib import Path
import tempfile
import unittest

from live_report import analyze, offset


class LiveReport(unittest.TestCase):
    def setUp(self):
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.root = Path(td.name)
        (self.root / "build").mkdir()
        self.client = self.root / "build/hdmi-0-live.client"
        self.client.write_text(
            "2 4130000 4130100 4132000 0 8000 -\n"
            "3 4150000 4150100 4153000 0 7500 -\n"
        )
        (self.root / "hdmi.socket").write_text(
            "1 1000000 11000 0 0\n2 4100000 7200 1 0\n"
            "3 4120000 13800 1 0\n4 6000000 12000 0 0\n"
        )
        (self.root / "clock.txt").write_text(
            "[3000000,-10000,2000]\n[5000000,-10000,2500]\n"
        )
        (self.root / "hdmi.ve").write_text(
            "1 4100010 4100050 4112000 4106500 4106700 4111900 4112300 4112400\n"
            "1 4120010 4120050 4132100 4126100 4126200 4131900 4132200 4132300\n"
        )
        (self.root / "watch.log").write_text(
            "tick 4000000 60000 0 0 1000 1 1\ntick 4900000 61000 0 0 901000 109 109\n"
        )

    def test_early_and_late(self):
        report = analyze(self.root, "hdmi")
        self.assertEqual(report["mac_ms"], [22.5, 23.0, 23.0])
        self.assertEqual(report["decoded_partial"], 2)
        self.assertEqual(report["before_last"], 1)
        self.assertEqual(report["eth0_mbps"], 8)
        self.assertEqual(report["irq_s"], 120)

    def test_same_duration(self):
        limited = analyze(self.root, "hdmi", 1)
        self.assertEqual(limited["window_s"], 1)
        self.assertEqual(limited["mean_au_bytes"], 7750)
        with self.assertRaisesRegex(ValueError, "exceeds steady"):
            analyze(self.root, "hdmi", 2)

    def test_wrong_scene(self):
        self.client.write_text(self.client.read_text().replace("-", "synthetic"))
        with self.assertRaisesRegex(ValueError, "HDMI"):
            analyze(self.root, "hdmi")

    def test_no_matches(self):
        self.client.write_text("9 4150000 4150100 4153000 0 7500 -\n")
        with self.assertRaisesRegex(ValueError, "empty sample"):
            analyze(self.root, "hdmi")

    def test_offset(self):
        samples = [[20, 8, 4], [40, 14, 5]]
        self.assertEqual([offset(samples, t) for t in (0, 30, 50)], [8, 11, 14])
