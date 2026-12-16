"""Exercise qualification and rollback guards without opening video or I2C."""
from pathlib import Path
import runpy
import sys
import tempfile
import types
import unittest
from unittest.mock import Mock, call, patch

HERE = Path(__file__).resolve().parent


def require(value, message):
    if not value:
        raise RuntimeError(message)


class TestRGB(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        hw = types.ModuleType("bridge")
        hw.require = require
        hw.RUN = root / "run"
        hw.RUN.mkdir()
        session = types.SimpleNamespace(CONFIG=root)
        self.hw = hw
        self.video = b"1 0 9 30 150 5000 0 2304x1440\n"
        (root / "mode").write_text("dvbm\n")
        self.save(self.video)
        before = sys.path[:]
        try:
            with patch.dict(sys.modules, bridge=hw, session=session):
                self.m = runpy.run_path(str(HERE / "rgb-service.py"))
        finally:
            sys.path[:] = before

    def save(self, data):
        for folder in (self.hw.RUN, self.hw.RUN.parent):
            (folder / "video").write_bytes(data)

    def test_projection_and_rate(self):
        self.assertEqual(self.m["profile"](), (self.video, 0))
        self.save(self.video.replace(b"1 0 ", b"1 40 "))
        self.assertEqual(self.m["profile"]()[1], 40000)
        (self.hw.RUN / "video").write_bytes(self.video)
        with self.assertRaisesRegex(RuntimeError, "differs"):
            self.m["profile"]()

    def test_require_wide_dvbm_422(self):
        for v in (b"0" + self.video[1:], self.video.replace(b"2304x1440", b"1920x1080"),
                  self.video.replace(b"1 0 ", b"1 65 ")):
            self.save(v)
            with self.assertRaisesRegex(RuntimeError, "requires"):
                self.m["profile"]()
        self.save(self.video)
        (self.hw.RUN.parent / "mode").write_text("normal\n")
        with self.assertRaisesRegex(RuntimeError, "requires"):
            self.m["profile"]()

    def test_csi(self):
        text = ("csi size err: 0\n  err fs/fe not match: 0\nerr frm seq: 0\n"
                "err crc: 1\nerr ecc2: 0\nerr ctrl: 0\n")
        read = self.m["csi_errors"]
        self.assertEqual(read(text), (0, 0, 0, 1, 0, 0))
        self.assertNotEqual(read(text), read(text.replace("crc: 1", "crc: 2")))
        with self.assertRaisesRegex(RuntimeError, "no CSI counter"):
            read(text.replace("err ecc2", "err ecc1"))

    def test_unowned_post_stop_never_touches_bridge(self):
        f = self.m["restore"]
        tmp = self.hw.RUN
        with patch.dict(f.__globals__, OWNED=tmp / "owned", PROJECTION=tmp / "profile"):
            (tmp / "profile").write_bytes(self.video)
            f()
            self.assertFalse((tmp / "profile").exists())

    def armed_relock(self):
        path = HERE.parent / "rgb888"
        before = sys.path[:]
        try:
            sys.path.insert(0, str(path))
            hw = runpy.run_path(str(path / "lab.py"))
        finally:
            sys.path[:] = before
        root = self.hw.RUN
        for name in ("RESET", "ACTIVE", "DIRTY"):
            (root / name).touch()
        f = hw["relock"]
        return f, {k: root / k for k in ("RESET", "ACTIVE", "MOD", "DIRTY")}

    def test_post_stop_does_not_touch_other_mode(self):
        f = self.m["restore"]
        tmp = self.hw.RUN
        for mine, other in ((b"hd", b"wide"), (b"wide", b"hd")):
            (tmp / "owned").write_bytes(other)
            (tmp / "profile").write_bytes(self.video)
            lock = Mock(side_effect=AssertionError("foreign owner"))
            with patch.dict(f.__globals__, OWNED=tmp / "owned", PROJECTION=tmp / "profile",
                            OWNER_MODE=mine, exclusive=lock):
                f()
                lock.assert_not_called()
                self.assertEqual((tmp / "owned").read_bytes(), other)
                self.assertEqual((tmp / "profile").read_bytes(), self.video)

    def test_wide_grouped_apply_and_revert(self):
        relock, paths = self.armed_relock()
        paths["DIRTY"].unlink()
        program = relock.__globals__["program"]
        regs = (0xb041, 0xa055, 0xa057, 0xc217, 0xc212, 0xa050)
        before = (0x23, 0xfc, 0, 0x24, 0x1e, 0)
        target = (0x33, 0, 0, 0x26, 0x24, 4)
        # Match the partial state seen in a failed 1440p acquisition.
        partial = (0x33, *before[1:])
        for observed in (target, partial):
            writes = []
            def write(pairs):
                writes.append(tuple(pairs))
            read = Mock(side_effect=[before, observed, before])
            clock = Mock(return_value=0xd0)
            with patch.dict(program.__globals__, **paths, REGS=regs, ORIGINAL=before,
                            TARGET=target, ready=lambda: True, hardware=read,
                            transfer_pairs=write, clock_state=clock, time=Mock()):
                if observed == target:
                    program(restart_tx=True, grouped=True)
                else:
                    with self.assertRaisesRegex(RuntimeError, "physical readback mismatch"):
                        program(restart_tx=True, grouped=True)
                self.assertTrue(paths["DIRTY"].exists())
                self.assertEqual(clock.call_args_list, [call("clock-before"), call("clock-after")])
                program(revert=True)
                self.assertEqual(writes, [tuple(zip(regs, target)), tuple(zip(regs, before))[::-1]])
                paths["DIRTY"].unlink()

    def test_grouped_relock_preserves_calibration_and_checks_clock(self):
        f, paths = self.armed_relock()
        write = Mock()
        read = Mock(side_effect=[0xd0, 0x90])
        with patch.dict(f.__globals__, **paths, ready=lambda: True, transfer_pairs=write,
                        clock_state=read, time=Mock()):
            f(0xd0, grouped=True)
            self.assertEqual(write.call_args_list, [
                call([(0xB044, 0x90)], close=False),
                call([(0xB044, 0xd0)]),
            ])
            read.assert_called_once_with("clock-after")
            with self.assertRaisesRegex(RuntimeError, "clock control changed"):
                f(0xd0, grouped=True)

    def test_grouped_pulse_always_releases_control(self):
        f, paths = self.armed_relock()
        write = Mock(side_effect=[RuntimeError("fixture"), None])
        with patch.dict(f.__globals__, **paths, ready=lambda: True, transfer_pairs=write):
            with self.assertRaisesRegex(RuntimeError, "fixture"):
                f(0xd0, grouped=True)
            self.assertTrue(paths["DIRTY"].exists())
            self.assertEqual(write.call_count, 2)
            write.assert_called_with([(0xB044, 0xd0)])


if __name__ == "__main__":
    unittest.main()
