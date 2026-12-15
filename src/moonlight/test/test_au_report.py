"""Whole-frame timestamp matching for the local and Mac stages."""

import tempfile
import unittest
from pathlib import Path

from au_report import report


class WholeFrame(unittest.TestCase):
    def setUp(self):
        ctx = tempfile.TemporaryDirectory()
        self.addCleanup(ctx.cleanup)
        self.folder = root = Path(ctx.name)
        (root / "build").mkdir()
        (root / "clock").write_text("[0, 500, 2000]\n[6000000, 500, 1800]\n")
        (root / "a.ready").write_text(
            "4000000 4010000 1 0 1 100\n4020000 4030000 1 0 1 200\n4040000 4050000 1 0 1 300\n"
        )
        (root / "a.ingress").write_text(
            "4000001 4011000\n4020000 4031000\n4040000 4051000\n"
        )
        (root / "a.socket").write_text(
            "1 1000000 0 0 0\n10 4000001 12000 0 0\n11 4020000 12000 0 0\n12 4040000 12000 0 0\n13 5000000 0 0 0\n"
        )
        (root / "build/a-0-live.client").write_text(
            "10 4013000 4014000 4014500 2 3 -\n12 4053000 4054000 4054500 2 3 -\n"
        )

    def analyze(self):
        return report(self.folder, self.folder / "clock", ["a"], 1)["runs"]["a"]

    def test_memsink_clock_rounding_and_missing_frame(self):
        row = self.analyze()
        self.assertEqual(
            (row["produced"], row["received"], row["sent"], row["decoded"]),
            (3, 3, 3, 2),
        )
        self.assertEqual(row["ms"]["handoff"]["p50"], 1)
        self.assertEqual(row["ms"]["end_to_end"]["p50"], 15)
        self.assertEqual(row["ms"]["gap"]["p50"], 40)

    def test_direct_requires_exact_stamp(self):
        path = self.folder / "a.ready"
        path.write_text(path.read_text().replace(" 1 0 1 ", " 1 1 0 "))
        with self.assertRaisesRegex(ValueError, "No matched frames"):
            self.analyze()

    def test_no_ambiguous_match(self):
        with (self.folder / "a.ingress").open("a") as f:
            print(4000000, 4011000, file=f)
        with self.assertRaisesRegex(ValueError, "Ambiguous"):
            self.analyze()

    def test_unbracketed_clock(self):
        (self.folder / "clock").write_text("[0, 0, 2000]\n[4015000, 0, 2000]\n")
        with self.assertRaisesRegex(ValueError, "Unbracketed"):
            self.analyze()

    def test_measures_final_send_for_split(self):
        path = self.folder / "a.socket"
        path.write_text(
            path.read_text().replace("4000001 12000 0 0", "4000001 8000 1 0")
        )
        (self.folder / "a.tail").write_text("10 4000001 12500 2 0\n")
        row = self.analyze()
        self.assertEqual(row["split"], 1)
        self.assertEqual(row["ms"]["udp"]["maximum"], 12.5)
        self.assertEqual(row["ms"]["first_udp"]["maximum"], 12)

    def test_tail_must_match_timestamp(self):
        (self.folder / "a.tail").write_text("10 4000002 12500 2 0\n")
        with self.assertRaisesRegex(ValueError, "Unmatched"):
            self.analyze()

    def test_no_duplicate_runs(self):
        with self.assertRaisesRegex(ValueError, "Repeated"):
            report(self.folder, self.folder / "clock", ["a", "a"], 1)
