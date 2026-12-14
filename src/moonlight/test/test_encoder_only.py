"""Validate measurements without accessing any device."""

import unittest

from encoder_only import summary


class TestEncoderOnly(unittest.TestCase):
    def test_whole(self):
        rows = [[0, 1000, 12700, 12700, 0, 800, 0]]
        self.assertEqual(summary(rows, False)["full_ms"], [11.7, 11.7])
        with self.assertRaises(ValueError):
            summary(rows, True)

    def test_split(self):
        rows = [
            [0, 0, 7000, 12000, 512, 1500, 0],
            [1, 18000, 26000, 30000, 510, 1700, 0],
        ]
        result = summary(rows, True)
        self.assertEqual(result["first_ms"], [7.5, 8.0])
        self.assertEqual(result["early"], 2)
        with self.assertRaises(ValueError):
            summary(rows, False)

    def test_corrupt_or_forwarded(self):
        for data in (
            [],
            [[0, 0, 2, 1, 1, 8, 0]],
            [[0, 0, 1, 2, 4, 4, 0]],
            [[0, 0, 1, 2, 1, 4, 1]],
        ):
            with self.assertRaises(ValueError):
                summary(data, True)
