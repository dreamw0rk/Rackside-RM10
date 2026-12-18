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
        self.config = self.run / "userdata"
        self.config.mkdir()
        self.profile = self.config / "video"
        for k, v in (("RUN", self.run), ("CONFIG", self.config), ("OVERRIDE", self.override)):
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
            "video.1920x1081.1.0.9.20.350.2000.2500",
        ):
            with self.assertRaises(SystemExit):
                c.parse_video(t)

    def test_prepare_restores_all_fields_without_rewriting_profile(self):
        action = "video.2304x1440.1.60.12.30.200.6000.1200"
        c.apply_video(action, self.info)
        live = self.run / "video"
        self.assertEqual(self.profile.stat().st_mode & 0o777, 0o600)
        inode = self.profile.stat().st_ino
        live.unlink()
        with patch.object(c.os, "geteuid", return_value=0), \
                patch.object(c.os, "uname", return_value=Mock(release="6.12.69-rm10-slice1")), \
                patch.object(c, "setup"):
            c.main(["prepare"])
        self.assertEqual(live.stat().st_mode & 0o777, 0o644)
        self.assertEqual(c.read_video(live), c.parse_video(action))
        c.apply_video(action, self.info)
        self.assertEqual(self.profile.stat().st_ino, inode)

    def test_display_uses_saved_resolution_even_without_moonlight(self):
        for size, flag in c.TIMINGS.items():
            self.profile.write_text("0 0 9 20 150 5000 0 " + size + "\n")
            with patch.object(c.os, "geteuid", return_value=0), \
                    patch.object(c.os, "uname", return_value=Mock(release="6.12.69-rm10-slice1")), \
                    patch.object(c.os, "execv") as launch:
                c.main(["display"])
            argv = launch.call_args.args[1]
            self.assertEqual(argv[1:argv.index("-p")], flag.split())
            self.assertEqual(argv[-4:], ["-p", "/userdata/system/kvmd/privacy", "-w", "/run/kvmd/ustreamer.sock"])
            self.assertFalse((self.run / "video").exists())

    def test_corrupt_or_missing_profile_keeps_hdmi_available(self):
        c.restore_video()
        self.assertFalse(self.profile.exists())
        for data in (b"\xff", b"x"*128, b"1 40 9 20", b"1 40 9 30 150 5000 0 1920x1081\n",
                     b"0 0 9 20 150 5000 0 -W\n", b"0 0 9 20 150 5000 0 1920x1200"):
            self.profile.write_bytes(data)
            c.restore_video()
            self.assertEqual(c.saved_video(), (c.parse_video(c.DEFAULT), True))
            self.assertEqual(c.read_video(self.run / "video"), c.parse_video(c.DEFAULT))
            self.assertEqual(self.profile.read_bytes(), data)
        c.apply_video(c.DEFAULT, self.info)
        self.assertFalse(c.saved_video()[1])

    def test_failed_flash_write_keeps_previous_values(self):
        c.apply_video(c.DEFAULT, self.info)
        old = self.profile.read_bytes()
        rename = c.os.replace
        def fail_flash(src, dst):
            if dst == self.profile:
                raise OSError("read-only userdata")
            rename(src, dst)
        with patch.object(c.os, "replace", side_effect=fail_flash), self.assertRaises(OSError):
            c.apply_video("video.2304x1440.1.60.9.30.150.5000.0", self.info)
        self.assertEqual(self.profile.read_bytes(), old)
        self.assertEqual((self.run / "video").read_bytes(), old)
        self.assertEqual(list(self.config.iterdir()), [self.profile])

    def test_active_session(self):
        with (
            patch.object(c, "status", return_value=dict(self.info, session=True)),
            self.assertRaises(SystemExit),
        ):
            c.apply_web(c.DEFAULT)
        self.assertFalse((self.run / "video").exists())

    def test_ultrawide_timing(self):
        text = "Active width: 3440\nActive height: 1440\nprogressive (40.00 frames per second)"
        for rate in ("40.00", "39.99", "50.00", "30.00"):
            with patch.object(c.sp, "check_output", return_value=text.replace("40.00", rate)):
                self.assertEqual(c.timing(), "3440x1440" if rate in ("40.00", "39.99") else "")

    def test_color_modes(self):
        for size in c.TIMINGS:
            action = f"video.{size}.1.0.9.20.350.2000.2500"
            if size == "3440x1440":
                with self.assertRaises(ValueError):
                    c.validate_video(action)
            else:
                self.assertEqual(c.validate_video(action)["adaptive"], 1)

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
        c.apply_video("video.2304x1440.1.60.9.30.150.5000.0", self.info)
        original = self.profile.read_bytes()
        with (
            patch.object(c.sp, "run", return_value=Mock(returncode=1)) as start,
            patch.object(c, "timing", return_value=""),
            patch.object(c.time, "sleep"),
            self.assertRaises(SystemExit),
        ):
            c.apply_video(c.DEFAULT.replace("2304x1440", "1920x1080"), self.info)
        self.assertFalse(self.override.exists())
        self.assertEqual(self.profile.read_bytes(), original)
        self.assertEqual((self.run / "video").read_bytes(), original)
        self.assertEqual(start.call_args.args[0], ["systemctl", "start", c.UNIT])
