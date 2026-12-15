import tempfile
from pathlib import Path
from unittest import TestCase

from net_report import packet_times, score


class NetworkTiming(TestCase):
    def test_network_and_decoder_pauses(self):
        rows = [
            (1, 101, 102, 104, 0, 16),
            (2, 50100, 50101, 50102, 0, 16),
            (4, 51100, 51150, 100000, 0, 16),
            (5, 116000, 116500, 117000, 0, 16),
        ]
        result = score(rows, {1: 100, 2: 50000, 4: 51000}, 0, 110000)
        self.assertEqual(result["pauses_over_40ms"], 2)
        self.assertEqual(result["also_over_40ms_at_kernel"], 1)
        self.assertEqual(result["missing_ids"], 1)

    def test_missing_or_impossible_timestamps(self):
        rows = [
            (1, 101, 102, 104, 0, 16),
            (2, 50100, 50101, 50102, 0, 16),
            (3, 100100, 100150, 100200, 0, 16),
        ]
        for packets in ({1: 100}, {1: 100, 2: 50101}):
            with self.assertRaises(ValueError):
                score(rows, packets, 0, 80000)

    def test_packet_trace(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "data"
            p.write_text("1 107 111\n1 104 112\ndone\n")
            self.assertEqual(packet_times(p), ({1: 104}, [4, 8]))
            for body in ("1 107 111\n", "1 107 111\ninvalid\n", "1 108 107\ndone\n"):
                p.write_text(body)
                with self.assertRaises(ValueError):
                    packet_times(p)
