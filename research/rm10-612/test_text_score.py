import struct
import unittest
from text_score import frames


class TestTextScore(unittest.TestCase):
    def test_length_prefixed_records(self):
        record = struct.pack("<II", 6, 17000) + b"123456"
        self.assertEqual(list(frames(record * 2)), [(b"123456", 17000)] * 2)
        for data in [record[:-1], record + b"x", struct.pack("<II", 6, 0) + b"123456"]:
            with self.assertRaises(ValueError):
                list(frames(data))
