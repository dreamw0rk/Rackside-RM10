"""Offline timing regressions for the synthetic fixture."""

import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import report


class FrameMatching(unittest.TestCase):
    def setUp(self):
        d = TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.base = Path(d.name) / "trial-20-0-hy.client"
        self.base.with_suffix(".clock").write_text(
            json.dumps([[[2000, 0, 0]], [[2000, 0, 8000000]]])
        )
        # The first message is NV12, so client HEVC sequence numbers start at 1.
        # Two identical HEVC payloads arrive in a burst after a long stall.
        self.base.with_suffix(".server").write_text(
            "0 0 1000 N 88 aa\n"
            "180 3000000 3001000 H 10 bb\n"
            "181 3016000 3017000 H 10 cc\n"
            "182 3032000 3033000 H 10 cc\n"
            "360 6000000 6001000 H 10 dd\n"
        )
        self.base.write_text(
            "1 3002000 3002000 3003000 0 10 bb\n"
            "2 3517000 3517000 3518000 0 10 cc\n"
            "3 3519000 3519000 3520000 0 10 cc\n"
            "4 6002000 6002000 6003000 0 10 dd\n"
        )

    def test_ordered_delivery(self):
        for mode in ("hy", "ws"):
            path = self.base.with_name("trial-20-0-" + mode + ".client")
            if path != self.base:
                for ext in (".clock", ".server", ".client"):
                    path.with_suffix(ext).write_bytes(
                        self.base.with_suffix(ext).read_bytes()
                    )
            ids, trace = {}, {}
            report.process(path, indices=ids, trace=trace)
            self.assertEqual(ids, {180: 0, 181: 1, 182: 2})
            self.assertEqual(trace["decoded_ms"], [3, 518, 520])
            self.assertEqual(trace["encoded_ms"], [1, 17, 33])
            stats = report.summary([path])["pooled"][mode]
            self.assertEqual(stats["gaps_over_100ms"], 1)
            self.assertEqual(stats["total_ms"], [488, 502])
            self.assertEqual(stats["gap_max_ms"], 515)

    def test_reject_incorrect_index_or_payload(self):
        original = self.base.read_text()
        for a, b in (
            ("2 3517000", "9 3517000"),
            ("10 cc", "11 cc"),
            ("10 bb", "10 aa"),
        ):
            self.base.write_text(original.replace(a, b))
            with self.assertRaises(ValueError):
                report.process(self.base)


if __name__ == "__main__":
    unittest.main()
