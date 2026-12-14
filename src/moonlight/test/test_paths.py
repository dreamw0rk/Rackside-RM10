"""Offline timing regressions for the synthetic fixture."""

import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import crypto_report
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

    def test_unreceived_stall_survives_matching(self):
        source = self.base.with_suffix(".server")
        source.write_text(
            source.read_text().replace(
                "360 6000000", "183 3050000 5290000 H 10 ee\n360 6000000"
            )
        )
        ids = {}
        result = report.process(self.base, indices=ids)
        self.assertNotIn(183, ids)
        self.assertEqual(result["source_slowest_index"], 183)
        self.assertEqual(result["source_slowest_ms"], 2240)
        self.assertEqual(result["decoded_max_gap_ms"], 515)
        self.assertEqual(result["total_ms"], [488, 502])

    def test_both_encrypted_variants(self):
        paths = []
        for number, backend in enumerate(("portable", "armv8"), 1):
            path = self.base.with_name(f"arm{number}{backend}-60-0-ml.client")
            paths.append(path)
            path.write_text(
                "1 3002000 3002000 3003000 0 10 bb\n"
                "2 3018000 3018000 3019000 0 10 cc\n"
                "3 6002000 6002000 6003000 0 10 dd\n"
            )
            path.with_suffix(".server").write_text(
                self.base.with_suffix(".server")
                .read_text()
                .replace("182 3032000 3033000 H 10 cc\n", "")
            )
            path.with_suffix(".clock").write_bytes(
                self.base.with_suffix(".clock").read_bytes()
            )
            path.with_suffix(".ingress").write_text("10 1000 700 10 1710\n" * 2)
            path.with_suffix(".board").write_text(
                "180 3000000 0 300 100 64000\n190 3100000 100 320 110 65000\n"
            )
        result = crypto_report.compare(paths)
        self.assertEqual(result["common_frames_per_run"], 2)
        self.assertEqual(
            result["groups"]["armv8"]["sender_to_receiver_ms"], [0.29, 0.29]
        )
        self.assertEqual(result["groups"]["portable"]["packetize_ms"], [0.7, 0.7])
        with self.assertRaises(ValueError):
            crypto_report.compare(paths * 2)
        paths[0].with_suffix(".ingress").write_text("1000 1000 700 10 1710\n" * 2)
        with self.assertRaisesRegex(ValueError, "length mismatch"):
            crypto_report.compare(paths)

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
