"""No device or service access."""

import unittest
from unittest.mock import patch, Mock
from pathlib import Path
from tempfile import TemporaryDirectory
from rc2 import control as c


class TestVideoOptions(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.run = Path(tmp.name)
        self.override = self.run / "display.conf"
        for k, v in (("RUN", self.run), ("OVERRIDE", self.override)):
            p = patch.object(c, k, v)
            p.start()
            self.addCleanup(p.stop)
        self.info = dict(running=True, requested="dvbm", busy=False, session=False)

    def test_round_trip_without_hotplug(self):
        with patch.object(c.sp, "run", side_effect=AssertionError("no systemctl")):
            self.assertEqual(c.video_settings(), c.parse_video(c.DEFAULT))
            q = c.DEFAULT.replace(".0.0.9.", ".1.40.6.")
            c.apply_video(q, self.info)
            self.assertEqual(c.video_settings(), c.parse_video(q))
            self.assertEqual(
                (self.run / "video").read_text().split()[:3], ["1", "40", "6"]
            )

    def test_bad_inputs(self):
        for t in (
            c.DEFAULT + ".1",
            c.DEFAULT + "\n",
            c.DEFAULT.replace("150.", "0."),
            c.DEFAULT[:-1] + "3501",
            c.DEFAULT.replace("2304x1440", "3840x2160"),
            "video.1920x1080.1.0.9.20.350.2000.2500",
        ):
            with self.assertRaises(SystemExit):
                c.parse_video(t)

    def test_active_session(self):
        with (
            patch.object(c, "status", return_value=dict(self.info, session=True)),
            self.assertRaises(SystemExit),
        ):
            c.apply_web(c.DEFAULT)
        self.assertFalse((self.run / "video").exists())

    def test_timing_profiles(self):
        for size, flag in c.TIMINGS.items():
            with (
                patch.object(c.sp, "run", return_value=Mock(returncode=1)),
                patch.object(c, "timing", return_value=size),
                patch.object(c.time, "sleep"),
            ):
                c.apply_video(c.DEFAULT.replace("2304x1440", size), self.info)
            self.assertEqual(c.video_settings()["resolution"], size)
            self.assertIn(" " + flag + " ", c.display_override(size))

    def test_hotplug_rollback(self):
        with (
            patch.object(c.sp, "run", return_value=Mock(returncode=1)) as start,
            patch.object(c, "timing", return_value=""),
            patch.object(c.time, "sleep"),
            self.assertRaises(SystemExit),
        ):
            c.apply_video(c.DEFAULT.replace("2304x1440", "1920x1080"), self.info)
        self.assertFalse(self.override.exists())
        self.assertEqual(c.video_settings(), c.parse_video(c.DEFAULT))
        self.assertEqual(start.call_args.args[0], ["systemctl", "start", c.UNIT])
