"""Hardware-free regression tests for the installed session and state controls."""
import contextlib
import fcntl
import os
from pathlib import Path
import socket
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from rc2 import control, session


class TestRC2(unittest.TestCase):
    def setUp(self):
        stack = contextlib.ExitStack()
        self.addCleanup(stack.close)
        self.d = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        for name in ("STATE", "DV", "RUN"):
            stack.enter_context(patch.object(session, name, self.d))
        self.ready = self.d / "early"
        stack.enter_context(patch.object(session, "OWNER", self.d / "owned"))
        stack.enter_context(patch.object(session, "READY", self.ready))
        stack.enter_context(patch.object(session.pwd, "getpwnam",
                                         return_value=SimpleNamespace(pw_uid=os.getuid())))
        self.wire = self.d / "wire"
        self.wire.write_text("0")
        stack.enter_context(patch.object(session, "WIRE", self.wire))
        (self.d / "picture").touch()
        for key, path in {"CONFIG": self.d, "RUN": self.d, "MODE": self.d / "mode",
                          "ENABLED": self.d / "enabled"}.items():
            stack.enter_context(patch.object(control, key, path))
        self.addr = "192.168.2.3 44000 192.168.2.5 22"

    def test_lan_only(self):
        self.assertEqual(str(control.addresses(self.addr)[0]), "192.168.2.3")
        for bad in ("127.0.0.1", "0.0.0.0", "8.8.8.8", "192.168.2.5", "::1"):
            with self.assertRaises(ValueError):
                control.addresses(self.addr.replace("192.168.2.3", bad))

    def test_lease_identity_age_permissions_rate(self):
        lease = self.d / "hdmi.lease"
        lease.write_bytes((40000).to_bytes(4, "little"))
        lease.chmod(0o600)
        st = lease.stat()
        self.assertIsNone(session.lease(st.st_mtime_ns))
        with socket.socket(socket.AF_UNIX) as sock:
            path = self.d / f"au-{st.st_ino}.sock"
            sock.bind(str(path))
            path.chmod(0o600)
            self.assertEqual(session.lease(st.st_mtime_ns), (st.st_ino, 40000))
            self.assertIsNone(session.lease(st.st_mtime_ns + 750000000))
            self.assertIsNone(session.lease(st.st_mtime_ns - 1))
            path.chmod(0o660)
            self.assertIsNone(session.lease(st.st_mtime_ns))
            path.chmod(0o600)
            lease.chmod(0o644)
            self.assertIsNone(session.lease(st.st_mtime_ns))
            lease.chmod(0o600)
            for rate in (0, 999, 60001):
                lease.write_bytes(rate.to_bytes(4, "little"))
                self.assertIsNone(session.lease(lease.stat().st_mtime_ns))
        lease.rename(self.d / "other")
        lease.symlink_to(self.d / "other")
        self.assertIsNone(session.lease())

    def test_ultrawide_bypasses_isp(self):
        (self.d / "mode").write_text("dvbm")
        (self.d / "video").write_text("0 0 9 20 150 5000 0 3440x1440")
        with patch.object(session, "CONFIG", self.d), patch.object(session, "qualify_pair") as proof:
            session.qualify()
            session.monitor()
            proof.assert_not_called()
            self.assertFalse(session.READY.exists())
            self.assertEqual((self.d / "issue").read_text().strip(), "fullframe")
            with self.assertRaises(ValueError):
                session.workers("3440x1440")

    def test_timing(self):
        text = "Active width: 2304\nActive height: 1440\nFrame format: progressive\n(59.94 frames per second)"
        self.assertTrue(session.valid_timing(text))
        for size in session.SIZES:
            w,h = size.split("x")
            current = text.replace("2304", w).replace("1440", h)
            if w == "3440":
                self.assertFalse(session.valid_timing(current, size))
                current = current.replace("59.94", "40.00")
            self.assertTrue(session.valid_timing(current, size))
            self.assertFalse(session.valid_timing(current.replace("progressive", "interlaced"), size))
        for before, after in [("2304", "2560"), ("1440", "1080"), ("progressive", "interlaced"),
                              ("59.94", "30.00"), ("59.94", "60.50")]:
            self.assertFalse(session.valid_timing(text.replace(before, after)))

    @patch.object(session, "preflight", return_value="/dev/video11")
    def test_existing_web_capture_and_error_cleanup(self, check):
        with (self.d / "picture").open() as owner:
            fcntl.flock(owner, fcntl.LOCK_SH)
            with self.assertRaises(BlockingIOError), session.exclusive():
                self.fail("Two owners")
            check.assert_not_called()
        with self.assertRaisesRegex(RuntimeError, "fault"), session.exclusive():
            self.assertEqual(self.wire.read_text(), "2")
            raise RuntimeError("fault")
        self.assertEqual(self.wire.read_text(), "0")
        with session.exclusive() as (node, _):
            self.assertEqual(node, "/dev/video11")

    def test_forced_stop_only_restores_owned_route(self):
        self.wire.write_text("2")
        session.reset()
        self.assertEqual(self.wire.read_text(), "2")
        session.OWNER.touch()
        session.reset()
        self.assertEqual(self.wire.read_text(), "0")
        self.assertFalse(session.OWNER.exists())

    def test_fail_closed_if_proof_fails(self):
        self.ready.touch()
        with patch.object(session, "qualify", side_effect=RuntimeError("failed control")):
            session.main("qualify")
        self.assertFalse(self.ready.exists())

    @patch.object(session, "preflight", return_value="/dev/video11")
    def test_replaced_lease_cannot_start_worker(self, _):
        with patch.object(session, "lease", return_value=(2, 60000)), patch.object(session.sp, "Popen") as start:
            session.serve((1, 60000))
            start.assert_not_called()
        self.assertEqual(self.wire.read_text(), "0")

    def test_mode_change_refuses_live_session(self):
        (self.d / "state").mkdir()
        (self.d / "state/hdmi.lease").touch()
        with patch.object(control, "locked", return_value=contextlib.nullcontext()), patch.dict(os.environ, SSH_CONNECTION=self.addr), \
                patch.object(os, "geteuid", return_value=0), patch.object(os, "uname",
                return_value=SimpleNamespace(release="6.12.69-rm10-slice1")), \
                self.assertRaisesRegex(SystemExit, "Disconnect"):
            control.main(["mode", "normal"])

    def test_only_standalone_metadata_queries_skip_lock(self):
        import runpy
        import sys
        file = Path(__file__).parent / "rc2/capture.py"
        for args, metadata in [(["--version"], True), (["--features"], True),
                               (["--version", "--device=/dev/video0"], False), ([], False)]:
            with patch.object(sys, "argv", ["ustreamer", *args]), \
                    patch.object(os, "open", return_value=21), patch.object(os, "set_inheritable"), \
                    patch.object(os, "execv", side_effect=SystemExit), patch.object(fcntl, "flock") as lock:
                with self.assertRaises(SystemExit):
                    runpy.run_path(str(file))
                if metadata:
                    lock.assert_not_called()
                else:
                    lock.assert_called_once_with(21, fcntl.LOCK_SH)

    def test_startup_clock_relock(self):
        timing = "Active width: 2304\nActive height: 1440\nprogressive (59.94 frames per second)"
        (self.d / "mode").write_text("dvbm")
        replies = [session.sp.CalledProcessError(255, "query"), timing, "1080p",
                   session.sp.TimeoutExpired("query", 2), timing, timing]
        with patch.object(session, "CONFIG", self.d), patch.object(session.time, "sleep"), \
                patch.object(session.sp, "check_output", side_effect=replies) as query:
            session.wait_signal(session.time.monotonic()+10)
            self.assertEqual(query.call_count, 6)
            self.assertEqual(self.wire.read_text(), "0")

    def test_timing_timeout_permits_only_one_idle_recheck(self):
        (self.d / "mode").write_text("dvbm")
        now = [0.]
        with patch.object(session, "CONFIG", self.d), \
                patch.object(session.time, "monotonic", side_effect=lambda: now[0]), \
                patch.object(session.time, "sleep", side_effect=lambda t: now.__setitem__(0, now[0]+t)), \
                patch.object(session, "timing_ok", return_value=False), patch.object(session, "exclusive") as lock:
            session.main("qualify")
            lock.assert_not_called()
            self.assertFalse(self.ready.exists())
            self.assertEqual((self.d/"issue").read_text(), "timing")
            self.assertEqual(now[0], 12)
            with patch.object(session, "timing_ok", return_value=True), patch.object(session, "qualify") as proof:
                session.monitor()
                proof.assert_called_once()
            session.issue("proof")
            with patch.object(session,"qualify") as proof:
                session.monitor()
                proof.assert_not_called()

    def test_abort_during_relock(self):
        for mode in ("viewer", "normal"):
            (self.d / "mode").write_text("dvbm")
            (self.d / "hdmi.lease").unlink(missing_ok=True)
            def tick(_):
                if mode == "viewer":
                    (self.d / "hdmi.lease").touch()
                else:
                    (self.d / "mode").write_text("normal")
            with patch.object(session, "CONFIG", self.d), patch.object(session, "timing_ok", return_value=True), \
                    patch.object(session.time, "sleep", side_effect=tick), patch.object(session, "exclusive") as lock:
                session.main("qualify")
                self.assertFalse(self.ready.exists())
                lock.assert_not_called()

    def test_retry_requires_new_complete_proof(self):
        (self.d / "mode").write_text("dvbm")
        late = ValueError("missed repair deadline")
        with patch.object(session, "CONFIG", self.d), patch.object(session.time, "sleep"):
            for errors, attempts, ok in [([late, None], 2, True), ([late]*3, 3, False),
                                         ([ValueError("counter mismatch")], 1, False)]:
                with patch.object(session, "qualify_pair", side_effect=errors) as proof:
                    session.main("qualify")
                    self.assertEqual(self.ready.exists(), ok)
                    self.assertEqual(proof.call_count, attempts)

    def test_retry_boundaries_and_active_leases(self):
        (self.d / "mode").write_text("dvbm")
        with patch.object(session, "CONFIG", self.d), patch.object(session.time, "sleep"):
            with patch.object(session, "qualify_pair", side_effect=[session.BoundarySample("boundary"), None]) as probe:
                session.qualify()
                self.assertEqual(probe.call_count, 2)
                self.assertTrue(self.ready.exists())
            with patch.object(session, "qualify_pair", side_effect=lambda deadline: (self.d / "hdmi.lease").touch()):
                session.main("qualify")
                self.assertFalse(self.ready.exists())
            with patch.object(session, "qualify_pair") as probe:
                session.main("qualify")
                probe.assert_not_called()

    def test_after_late_event_only_one_new_check_and_only_after_idle(self):
        self.ready.touch()
        def check_idle():
            self.assertFalse(self.ready.exists())
            self.assertEqual(self.wire.read_text(), "0")
            return True
        with patch.object(session, "wait_idle", side_effect=check_idle) as idle, \
                patch.object(session, "qualify", side_effect=self.ready.touch) as qualify, \
                patch.object(session, "lease", return_value=(2, 60000)), \
                patch.object(session, "serve", return_value="late") as worker:
            session.monitor()
            self.assertEqual(worker.call_count, 2)
            idle.assert_called_once()
            qualify.assert_called_once()
            self.assertFalse(self.ready.exists())

    def test_idle_clock_resets_on_reconnection(self):
        (self.d / "mode").write_text("dvbm")
        flag = self.d / "hdmi.lease"
        samples = []
        def tick(_):
            samples.append(1)
            if len(samples) == 14:
                flag.touch()
            if len(samples) == 17:
                flag.unlink()
        with patch.object(session, "CONFIG", self.d), patch.object(session.time, "sleep", side_effect=tick):
            self.assertTrue(session.wait_idle())
            self.assertEqual(len(samples), 32)

    @patch.object(control.sp, "check_output", return_value="active")
    def test_status_does_not_disclose_address_or_files(self, _):
        control.MODE.write_text("dvbm")
        control.ENABLED.touch()
        (self.d / "address").write_text("RM10_BIND=192.168.2.5\nRM10_PEER=192.168.2.3\n")
        (self.d / "issue").write_text("proof")
        s = control.status()
        self.assertTrue(s["configured"])
        self.assertEqual((s["requested"], s["ready"], s["reason"]), ("dvbm", "normal", "proof"))
        self.assertNotIn("192.", str(s))
        self.ready.touch()
        self.assertEqual(control.status()["ready"], "dvbm")
        self.assertEqual(control.status()["reason"], "")
        (self.d / "address").write_text("RM10_BIND=192.168.2.5\nRM10_PEER=8.8.8.8\n")
        self.assertFalse(control.configured())

    @patch.object(control, "change")
    def test_web_rejects_sessions_busy_hardware_and_unknown_actions(self, change):
        info = dict(busy=False, session=True, configured=True, running=True, enabled=True,
                    requested="dvbm", ready="normal")
        with patch.object(control, "status", return_value=info), \
                patch.object(control.sp, "run", return_value=SimpleNamespace(returncode=0)) as fuser:
            for action in ("disable", "normal", "retry", "dvbm", "enable"):
                with self.assertRaises(SystemExit):
                    control.apply_web(action)
            info["session"] = False
            for action in ("retry", "pin", "address", "start", "status", "dvbm"):
                with self.assertRaises(SystemExit):
                    control.apply_web(action)
            change.assert_not_called()
            fuser.return_value.returncode = 1
            control.apply_web("retry")
            change.assert_called_once_with(["mode", "dvbm"])
            info.update(running=False, enabled=False)
            control.apply_web("enable")
            change.assert_called_with(["enable"])
