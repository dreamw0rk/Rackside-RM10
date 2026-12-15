import unittest
from stall_report import pauses


class StallReport(unittest.TestCase):
    def test_pause_and_split(self):
        sender = [(1, 1000, 100, 0, 0), (2, 17000, 50, 1, 0)]
        tails = [(2, 17000, 200, 2, 0)]
        client = [(1, 1200, 1300, 2000, 0, 12), (2, 68100, 68200, 70000, 0, 14)]
        e = pauses(sender, tails, client, {1: 1150, 2: 68000}, warm_us=0, end_us=0)[
            "pauses"
        ][0]
        self.assertEqual(e["final_send_gap_ms"], 16.1)
        self.assertEqual(e["first_packet_gap_ms"], 66.85)
        self.assertEqual(e["decoded_gap_ms"], 68)
        self.assertEqual(e["decoder_ms"], 1.8)
        for k in ({1: 1150}, {1: 1150, 2: 68200}):
            with self.assertRaises(ValueError):
                pauses(sender, tails, client, k, warm_us=0, end_us=0)

    def test_gaps_are_not_inferred_when_frames_are_missing(self):
        rows = [(1, 100, 1, 0, 0), (4, 50100, 1, 0, 0)]
        client = [(1, 104, 105, 106, 0, 9), (4, 50104, 50105, 50106, 0, 9)]
        r = pauses(rows, [], client, {1: 102, 4: 50102}, warm_us=0, end_us=0)
        self.assertEqual(r["pauses"][0]["skipped"], 2)
