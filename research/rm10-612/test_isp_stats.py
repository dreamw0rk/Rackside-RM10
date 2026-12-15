import unittest

from isp_stats import marker_row


class PhysicalInputTests(unittest.TestCase):
    def setUp(self):
        self.job = [1, 2, 1, 0, 1, 0, 100, 0, 11000, 912, 69, 0, 75, 0, 78, 0]

    def test_premature_read(self):
        row = marker_row(3, 903, self.job, [608, 615, 652, 7700])
        self.assertFalse(row["equal"])

    def test_rollover_before_marker(self):
        row = marker_row((255 << 16) | 1397, 810, self.job, [640, 645, 685, 9000])
        self.assertEqual(row["ids"], [255, 0, 0, 0])

    def test_crossing_during_marker(self):
        with self.assertRaisesRegex(ValueError, "frame boundary"):
            marker_row(15, 912, self.job, [608, 620, 658 | (1 << 16), 7700])

    def test_late_release(self):
        with self.assertRaisesRegex(ValueError, "late"):
            marker_row(10, 921, self.job, [640, 644, 768, 8100])

    def test_require_control(self):
        with self.assertRaisesRegex(ValueError, "early control"):
            marker_row(22, 925, self.job, [64, 69, 106, 1000])

    def test_reject_software_gate(self):
        self.job[7] = 8300
        with self.assertRaisesRegex(ValueError, "hardware"):
            marker_row(10, 921, self.job, [640, 644, 680, 8100])
