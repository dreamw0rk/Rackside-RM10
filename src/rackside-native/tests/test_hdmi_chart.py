# SPDX-License-Identifier: GPL-3.0-or-later
"""Cross-check the board's chart counters with the Mac reference pattern."""

import subprocess
import tempfile
import unittest
from pathlib import Path

import numpy as np
from hdmi_chart import from_measurement
from sdr import chart


class PhysicalPatternTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        cls.executable = Path(cls.directory.name) / "test-chart"
        lab = Path(__file__).resolve().parents[4] / "Prizma-OS/lab/rgb888"
        if not (lab / "test-chart.c").is_file():
            cls.directory.cleanup()
            raise unittest.SkipTest("needs the adjacent Prizma-OS lab")
        subprocess.run(
            ["cc", "-DRGB_CHART_ROI", "-Wall", "-Wextra", "-Werror", "-O2", lab / "test-chart.c", "-o", cls.executable],
            check=True,
        )

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    def run_probe(self, image, expected=0):
        reply = subprocess.run(
            [self.executable, str(image.shape[1])], input=image.tobytes(), stdout=subprocess.PIPE
        )
        self.assertEqual(reply.returncode, expected)
        return reply.stdout.decode()

    def test_uniform(self):
        for w, h in [(1920, 1080), (2304, 1440)]:
            rgb = chart(w, h)[0]
            for pattern in (rgb, (16 + rgb.astype(float) * 219 / 255).astype("u1")):
                text = self.run_probe(pattern)
                image, scope = from_measurement(text, w, h)
                self.assertEqual(scope, "whole_chart")
                self.assertTrue(np.array_equal(image, pattern))
                for corrupt in ["phase=0", "phase_bad=0", "saturated="]:
                    with self.assertRaises(ValueError):
                        from_measurement(text.replace(corrupt, "invalid"), w, h)

    def test_only_declared_panel_can_be_excluded(self):
        rgb = chart(1920, 1080)[0]
        rgb[1033:1068, 12:146] = [24, 92, 34]
        text = self.run_probe(rgb, 1)
        reconstructed, scope = from_measurement(text)
        self.assertEqual(scope, "visible_whole_chart")
        rgb[1033:1068, 12:146] = 128
        self.assertTrue(np.array_equal(reconstructed, rgb))
        with self.assertRaises(ValueError):
            from_measurement(text.replace("exclude=12,", "exclude=13,"))
        rgb[1032, 12] = 128
        with self.assertRaises(ValueError):
            from_measurement(self.run_probe(rgb, 1))

    def test_nonuniform(self):
        w, h = 1920, 1080
        rgb = chart(w, h)[0]
        rgb[0, 0, 0] = 1
        self.assertEqual(from_measurement(self.run_probe(rgb))[1], "stripes")
        rgb[-1, -1, 1] = 1
        self.assertEqual(from_measurement(self.run_probe(rgb))[1], "phase_means")

    def test_wrong_geometry_or_chroma(self):
        rgb = chart(1920, 1080)[0]
        for axis in (0, 1):
            self.run_probe(np.roll(rgb, 1, axis=axis), 1)
            self.run_probe(np.take(rgb, np.arange(rgb.shape[axis]) & ~1, axis=axis), 1)
        self.run_probe(rgb[:, :, ::-1], 1)
        self.run_probe(np.zeros_like(rgb), 1)


if __name__ == "__main__":
    unittest.main()
