"""Synthetic records. Never opens a capture device."""

from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from picture_stats import load_rows


class PictureTrace(TestCase):
    def load(self, text):
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "run.rows"
            path.write_text(text)
            return load_rows(path)

    def test_interleaved(self):
        t, u, c = self.load(
            "t 1 100 110 115 118 120\nc 1 0 0 0\nt 2 130 140 0 0 150\n"
            "u 1 145 148 151 512 1\nc 2 1 1 1\ndone\n"
        )
        self.assertEqual(t[1][4] - t[1][3], 2)
        self.assertEqual(c[2], [1, 1, 1])
        self.assertNotIn(2, u)

    def test_truncated(self):
        with self.assertRaises(ValueError):
            self.load("t 1 100 110 115 118 120\n")

    def test_before_fence(self):
        with self.assertRaises(ValueError):
            self.load("t 1 100 110 115 118 120\nu 1 119 130 140 512 1\ndone\n")

    def test_unsafe_suppression(self):
        with self.assertRaises(ValueError):
            self.load("t 1 100 110 0 0 120\nc 1 1 0 1\ndone\n")
