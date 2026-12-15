import io
import unittest
import numpy as np
from report import linear420, performance
from run import HEADER, check_header, exact


class TestDual(unittest.TestCase):
    def test_pair(self):
        pair = [2, 10, 11, 12, 17, 14, 18, 500, 250]
        self.assertEqual(check_header(HEADER.pack(*pair), 2, 2), pair)
        for index, value in [(0, 4), (3, 10), (4, 19), (5, 0), (7, 2), (8, 0)]:
            broken = pair.copy()
            broken[index] = value
            with self.assertRaises(ValueError):
                check_header(HEADER.pack(*broken), 2, 2)
        with self.assertRaises(ValueError):
            check_header(HEADER.pack(*pair), 2, 0)
        with self.assertRaises(EOFError):
            exact(io.BytesIO(b"1234"), 5)
        pair[5] = pair[8] = 0
        self.assertEqual(check_header(HEADER.pack(*pair), 2, 0), pair)

    def test_vertical(self):
        uv = np.array([[0, 40], [0, 40], [80, 120], [80, 120]], dtype=float)
        np.testing.assert_array_equal(
            linear420(uv), [[0, 40], [20, 60], [60, 100], [80, 120]]
        )

    def test_clock_and_separate_runs(self):
        # An arbitrary gap between runs must not be included in FPS.
        def run(origin):
            x = np.zeros((13, 4), dtype=np.float64)
            x[2] = origin + np.arange(4) * 20000
            x[3] = x[2] + 1000
            x[6] = x[3] + 12000
            x[7] = 62500
            x[9] = x[6] + 500000 + 4000
            x[10:] = x[9] + 2000
            clock = np.array([[1400, 500000, origin], [1400, 500000, origin + 90000]])
            return x, clock, 0

        result = performance([run(1), run(1000000000)])
        self.assertEqual(result["mac_fps"], 50)
        self.assertEqual(result["ready_ms"]["median"], 19)
        self.assertEqual(result["payload_mbps"], 25)
        self.assertEqual(result["main_mbps_at_60"], 30)
