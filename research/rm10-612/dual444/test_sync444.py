"""Test supervisor fail-closed behavior without board access."""

import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

import sync444 as sync


def require(ok, error):
    if not ok:
        raise RuntimeError(error)


class Supervisor(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(tmp.name)
        self.lab = lab = Mock(
            HERE=Path.cwd(), RUN=Path.cwd(), TARGET=(34,), edge_mask=123
        )
        lab.ready.return_value = True
        lab.ctl.return_value = "inactive"
        lab.require = require
        lab.hardware.return_value = lab.TARGET
        lab.verified.return_value = True

    def live(self):
        Path("single-open").touch()
        Path("measure-moonlight").touch()

    def test_live_no_reopen(self):
        self.live()
        with (
            patch.object(sync, "session") as session,
            patch.object(sync.sp, "run") as run,
        ):
            sync.verify(self.lab)
            run.assert_not_called()
            self.assertEqual(
                session.call_args.args[1]["env"], {"RM10_CONTROL_BITS": "123"}
            )
            self.assertEqual(session.call_args.kwargs, {"desktop": False})
            self.assertEqual(self.lab.hardware.call_count, 2)

    def test_desktop_requires_explicit_live_22(self):
        with patch.object(sync, "session") as session:
            with self.assertRaises(RuntimeError):
                sync.verify(self.lab, desktop=True)
            self.live()
            self.lab.TARGET = (33,)
            with self.assertRaises(RuntimeError):
                sync.verify(self.lab, desktop=True)
            session.assert_not_called()
            self.lab.TARGET = (34,)
            sync.verify(self.lab, desktop=True)
            self.assertEqual(session.call_args.kwargs, {"desktop": True})

    def test_drift_before_or_after(self):
        self.live()
        with patch.object(sync, "session") as session:
            self.lab.hardware.side_effect = [(24,), (34,), (24,)]
            with self.assertRaisesRegex(RuntimeError, "profile drift"):
                sync.verify(self.lab)
            session.assert_not_called()
            with self.assertRaisesRegex(RuntimeError, "after native"):
                sync.verify(self.lab)
            session.assert_called_once()

    def test_probe_rejects_geometry_only(self):
        with (
            patch.object(sync.sp, "run", return_value=Mock(returncode=42)),
            self.assertRaisesRegex(RuntimeError, "qualification"),
        ):
            sync.verify(self.lab)

    def test_rollback_on_launch_failure(self):
        def fail(cmd, *args):
            if cmd == "cp":
                Path("bench-home").mkdir()
            if cmd == "systemd-run":
                raise RuntimeError("launch")

        self.lab.call.side_effect = fail
        with patch.object(sync.sp, "run") as stop:
            with self.assertRaisesRegex(RuntimeError, "launch"):
                sync.session(self.lab, {})
            stop.assert_called_once()
            self.assertFalse(sync.ARMED.exists())
            self.assertFalse(Path("bench-home").exists())

    def test_keep_marker_on_failed_stop(self):
        self.lab.ctl.return_value = "active"
        sync.ARMED.touch()
        with patch.object(sync.sp, "run"):
            with self.assertRaisesRegex(RuntimeError, "still active"):
                sync.stop(self.lab)
            self.assertTrue(sync.ARMED.exists())

    def test_busy(self):
        self.lab.ready.return_value = False
        with self.assertRaisesRegex(RuntimeError, "exclusive"):
            sync.session(self.lab, {})
        self.lab.call.assert_not_called()
        self.assertFalse(sync.ARMED.exists())

    def test_dma_profile(self):
        child = {"env": {}}
        self.assertEqual(sync.select_sender(self.lab, child, False), "moonlight")
        self.assertEqual(sync.select_sender(self.lab, child, True), "desktop")
        Path("rgb-mode").write_text("dma\n")
        with self.assertRaisesRegex(RuntimeError, "live session"):
            sync.verify(self.lab)
        self.live()
        self.assertEqual(sync.select_sender(self.lab, child, False), "dma")
        self.assertEqual(child["env"], {})
        Path("rgb-mode").write_text("dma444\n")
        Path("rgb-swap").touch()
        self.assertEqual(sync.select_sender(self.lab, child, False), "dma444")
        self.assertEqual(child["env"], {"RM10_BGR": "1"})
        with self.assertRaisesRegex(RuntimeError, "profile 22"):
            sync.select_sender(self.lab, child, True)
        self.lab.TARGET = (35,)
        with self.assertRaisesRegex(RuntimeError, "profile 22"):
            sync.select_sender(self.lab, child, False)

    def test_dma_rejects_bad_markers_before_launch(self):
        self.live()
        for name in ("", "desktop", "dma-bars", "dma444 --extra"):
            Path("rgb-mode").write_text(name)
            with self.assertRaisesRegex(RuntimeError, "invalid DMA mode"):
                sync.session(self.lab, {"env": {}})
        Path("rgb-mode").unlink()
        Path("rgb-swap").touch()
        with self.assertRaisesRegex(RuntimeError, "missing DMA mode"):
            sync.session(self.lab, {"env": {}})
        Path("rgb-mode").symlink_to("missing")
        with self.assertRaisesRegex(RuntimeError, "unsafe RGB"):
            sync.session(self.lab, {"env": {}})
        self.lab.call.assert_not_called()
        self.assertFalse(sync.ARMED.exists())
