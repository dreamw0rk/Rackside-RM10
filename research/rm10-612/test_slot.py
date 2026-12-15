"""Offline tests for the two firmware entry points. No device access."""

import importlib.util
import os
from pathlib import Path
import sys
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import line_lab
import picture_lab

spec = importlib.util.spec_from_file_location("slot_ml", Path(__file__).with_name("slot-ml.py"))
slot = importlib.util.module_from_spec(spec)
spec.loader.exec_module(slot)


class TrialTests(unittest.TestCase):
    def test_only_extended_fit_gets_extra_time(self):
        for token, bound in [("", 1200), ("rm10.soak=84000", 1200),
                             ("xrm10.soak=8400", 1200), ("rm10.soak=8400", 8400)]:
            with self.subTest(token=token), patch.dict(os.environ, RM10_LAB_SOAK="1"), \
                    patch.object(Path, "read_text", return_value="rm10.trial=612 " + token):
                self.assertEqual(line_lab.guard_seconds(), bound)

    def test_count_limits_before_hardware(self):
        with patch.object(picture_lab.os, "geteuid", return_value=1):
            for mode, count, oracle in [(23, 432181, False), (23, 2001, True),
                                        (14, 2001, False), (23, 59, False)]:
                with self.assertRaisesRegex(RuntimeError, "Test configuration"):
                    picture_lab.run(mode, count, oracle=oracle)
            with self.assertRaisesRegex(RuntimeError, "Need root"):
                picture_lab.run(23, 432180)


class ControllerTests(unittest.TestCase):
    lan = "192.168.1.2 32100 192.168.1.3 22"

    def setUp(self):
        self.stub = Mock()
        for ctx in (patch.dict(sys.modules, deploy=self.stub),
                    patch.object(sys, "path", sys.path.copy()),
                    patch.object(sys, "argv", ["moonlight"]),
                    patch.dict(os.environ, SSH_CONNECTION=self.lan),
                    patch.object(os, "geteuid", return_value=0),
                    patch.object(os, "uname", return_value=SimpleNamespace(release="6.12.69-rm10-slice1"))):
            ctx.start()
            self.addCleanup(ctx.stop)

    def test_start(self):
        slot.main(["start"])
        self.stub.remote.assert_called_once_with(installed=slot.HERE, local_pin=None)
        self.assertEqual(sys.argv[1:], ["live", "direct", "segments"])

    def test_reject_untrusted_context(self):
        for connection in ("", self.lan.replace("192.168.1.2", "127.0.0.1"),
                           self.lan.replace("192.168.1.3", "8.8.8.8")):
            with patch.dict(os.environ, SSH_CONNECTION=connection), self.assertRaises(SystemExit):
                slot.main(["start"])
        with patch.object(os, "geteuid", return_value=1), self.assertRaises(SystemExit):
            slot.main(["start"])
        with self.assertRaises(SystemExit):
            slot.main(["bench"])
        self.stub.remote.assert_not_called()

    def test_pin_is_not_a_command_argument(self):
        with patch.object(slot.getpass, "getpass", return_value="12x4"), self.assertRaises(SystemExit):
            slot.main(["pin"])
        self.stub.remote.assert_not_called()
        with patch.object(slot.getpass, "getpass", return_value="0123"):
            slot.main(["pin"])
        self.stub.remote.assert_called_once_with(installed=slot.HERE, local_pin=b"0123")
        self.assertNotIn("0123", sys.argv)
