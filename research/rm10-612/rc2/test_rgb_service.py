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


    def wide_env(self, irqs=None, divider=0x33, lock=0x55):
        root = self.hw.RUN
        before = (0x23, 0xfc, 0, 0x24, 0x1e, 0)
        target = (0x33, 0, 0, 0x26, 0x24, 4)
        guard = Mock(side_effect=irqs) if irqs else Mock(return_value=7)
        fn = self.m["prepare_wide"]
        env = fn.__globals__
        ctx = patch.dict(env, FULL=True, SIZE=env["WIDE"], AVI="12080800", bridge_irq=guard,
                         time=types.SimpleNamespace(monotonic=env["time"].monotonic, sleep=Mock()))
        ctx.start()
        self.addCleanup(ctx.stop)
        hw = self.hw
        for name in ("RESET", "ACTIVE", "DIRTY", "MOD"):
            setattr(hw, name, root / name)
        hw.RESET.touch()
        hw.ACTIVE.touch()
        hw.ORIGINAL, hw.TARGET = before, target
        hw.REGS = (0xb041, 0xa055, 0xa057, 0xc217, 0xc212, 0xa050)
        hw.NORMAL, hw.ORIG = (30, 36), (1, 1)
        hw.ready = lambda: True
        hw.status = lambda: env["SIZE"]
        hw.hardware = lambda label, **kwargs: before
        hw.verified = lambda d, size: True
        hw.snapshot = Mock(return_value=dict(tx=hw.NORMAL, mode=hw.ORIG, avi=env["AVI"], csc=[0,252]))
        hw.clock_state = lambda label: 0xd0
        hw.quiet = Mock()
        hw.event = Mock()
        hw.TOOL = "fixture"
        hw.lt = types.SimpleNamespace(**runpy.run_path(str(HERE.parent/"rgb888/lt_read.py")))
        hw.lt.transfer = Mock(return_value=(bytes([divider]), bytes([lock]), bytes.fromhex("12080800")))
        hw.call = Mock(return_value="33 00 00 24 00 00 00 00 26 04")
        return fn

    def test_preflight_reads_are_bounded_and_ordered(self):
        fn = self.wide_env()
        fields = tuple((0xc200+i,1) for i in range(11))
        read = self.hw.lt.transfer
        read.side_effect = lambda tool, batch: [bytes([reg&255]) for reg, _ in batch]
        self.assertEqual(self.m["wide_read"]("fixture", fields), [bytes([i]) for i in range(11)])
        self.assertEqual([len(c.args[1]) for c in read.call_args_list], [4,4,3])
        self.assertEqual(fn.__globals__["time"].sleep.call_count, 2)

    def test_quiet_keeps_duration_after_failed_timing(self):
        lab, _ = self.armed_relock()
        env = lab.__globals__
        ticks = [0.]
        clock = types.SimpleNamespace(monotonic=lambda: ticks[0],
                                      sleep=lambda s: ticks.__setitem__(0,ticks[0]+s))
        wh = (2304,1440)
        reads = Mock(side_effect=[wh,None]+[wh]*10)
        with patch.dict(env, time=clock, status=reads):
            env["quiet"](wh,.55,3,precise=True)
            self.assertAlmostEqual(ticks[0],1.15)
            self.assertEqual(reads.call_count,5)
            self.assertIs(env["quiet"](wh,.55,3,precise=True,unchanged=lambda:False),False)
            self.assertEqual(reads.call_count,5)

    def test_irq_while_waiting_discards_source_without_writing(self):
        fn = self.wide_env()
        self.hw.quiet.side_effect = [None,False,None,None,None,None]
        self.assertEqual(fn(),7)
        self.assertEqual(self.hw.snapshot.call_count,2)
        self.hw.call.assert_called_once()

    def test_paced_snapshot_and_profile_match_original_reads(self):
        self.wide_env()
        lab, _ = self.armed_relock()
        env = lab.__globals__
        regs = {
            0xa000:"1605", 0xd20c:"492503030155", 0xc20c:"0900", 0xc206:"05a0",
            0xc212:"1e", 0xc217:"24", 0x022e:"01", 0x0237:"01", 0xc071:"12080800",
            0xa050:"00", 0xa055:"fc", 0xa057:"00", 0xb03a:"3801", 0xb03e:"10101023",
        }
        def fixture(tool, fields):
            data = [bytes.fromhex(regs[reg]) for reg, _ in fields]
            self.assertEqual(list(map(len, data)), [count for _,count in fields])
            return data
        self.hw.lt.transfer.side_effect = fixture
        with patch.dict(env, event=Mock(), REGS=self.hw.REGS), patch.object(env["lt"], "transfer", fixture):
            reader = self.m["wide_read"]
            obs = env["snapshot"](reader=reader)
            self.assertEqual(obs, env["snapshot"]())
            self.assertTrue(env["verified"](obs,(2304,1440)))
            self.assertEqual(obs["mode"], self.hw.ORIG)
            self.assertEqual(env["hardware"]("init",reader=reader), self.hw.ORIGINAL)
            self.assertEqual(env["hardware"]("init"), self.hw.ORIGINAL)
        self.assertEqual([len(c.args[1]) for c in self.hw.lt.transfer.call_args_list], [4,4,3,4,3])

    def test_repeated_relocks_share_a_bounded_passive_wait(self):
        fn = self.wide_env([1,2, 2,2,2, 2,2,2])
        self.assertEqual(fn(),2)
        calls=self.hw.quiet.call_args_list
        self.assertEqual(calls[0].args[2],9)
        self.assertEqual(calls[1].args[2],16)
        self.hw.call.assert_called_once()

    def test_preflight_deadline_expired_prevents_commit(self):
        fn = self.wide_env()
        clock = fn.__globals__["time"]
        clock.monotonic = Mock(side_effect=[0,0,0,0,43])
        with self.assertRaisesRegex(RuntimeError, "wide no longer idle"):
            fn()
        self.hw.call.assert_not_called()
        self.assertFalse(self.hw.DIRTY.exists())

    def test_preflight_read_error_aborts_before_dirty(self):
        fn = self.wide_env()
        self.hw.lt.transfer.side_effect = [list(range(4)), OSError("fixture")]
        self.hw.snapshot.side_effect = lambda label, reader: reader("fixture", tuple(range(11)))
        with self.assertRaisesRegex(OSError, "fixture"):
            fn()
        self.assertEqual(self.hw.lt.transfer.call_count,2)
        self.hw.call.assert_not_called()
        self.assertFalse(self.hw.DIRTY.exists())

    def test_gate_released_single_commit(self):
        fn = self.wide_env()
        self.assertEqual(fn(), 7)
        hw = self.hw
        self.assertTrue(hw.DIRTY.is_file())
        hw.call.assert_called_once()
        words = list(hw.call.call_args.args[4:])
        self.assertEqual(words[:6], hw.lt.gate(True))
        self.assertEqual(words[-6:], hw.lt.gate(False))
        self.assertEqual(sum(w.startswith(("w","r")) for w in words),24)
        bank = None
        reads, writes = [], []
        chunks = iter(words[6:-6])
        for op in chunks:
            offset = int(next(chunks),16)
            if op == "w1@0x2b":
                reads.append((bank*256+offset,next(chunks)))
                continue
            self.assertEqual(op, "w2@0x2b")
            val = int(next(chunks),16)
            if offset == 0xff:
                bank = val
            else:
                writes.append((bank*256+offset, val))
        self.assertEqual(writes, list(zip(hw.REGS,hw.TARGET)))
        self.assertEqual(reads, [(0xb041,"r1"), (0xa055,"r1"), (0xa057,"r1"),
                                 (0xc212,"r6"), (0xa050,"r1")])
        hw.lt.transfer.assert_called_once_with(hw.TOOL, ((0xb041,1),(0xd211,1),(0xc071,4)))

    def test_irq_during_preflight_rechecks_before_single_write(self):
        fn = self.wide_env([1,2, 2,2,2, 2,2,2])
        self.assertEqual(fn(),2)
        self.assertEqual(self.hw.snapshot.call_count,2)
        self.hw.call.assert_called_once()

    def test_transient_firmware_modes_never_authorize_writes(self):
        fn = self.wide_env()
        ok = self.hw.snapshot.return_value
        self.hw.snapshot.side_effect = [dict(ok,mode=[1,255]),dict(ok,mode=[0,1]),ok]
        self.assertEqual(fn(),7)
        self.assertEqual(self.hw.snapshot.call_count,3)
        self.hw.call.assert_called_once()

    def test_observed_relock_then_unsettled_second_mode_byte(self):
        fn = self.wide_env([1,1,2, 2,2, 2,2,2,2,2,2])
        ok = self.hw.snapshot.return_value
        self.hw.snapshot.side_effect = [ok,dict(ok,mode=(1,0)),ok]
        self.assertEqual(fn(),2)
        self.assertEqual(self.hw.snapshot.call_count,3)
        self.hw.call.assert_called_once()

    def test_transient_with_changed_tx_rejected_without_waiting(self):
        fn = self.wide_env()
        self.hw.snapshot.return_value.update(mode=(1,0),tx=(36,38))
        with self.assertRaisesRegex(RuntimeError, "unqualified"):
            fn()
        self.assertEqual(self.hw.snapshot.call_count,1)
        self.hw.call.assert_not_called()

    def test_persistent_transient_expires_without_programming(self):
        fn = self.wide_env()
        self.hw.snapshot.return_value["mode"] = [1,255]
        with self.assertRaisesRegex(RuntimeError, "no stable source"):
            fn()
        self.hw.call.assert_not_called()
        self.assertFalse(self.hw.DIRTY.exists())

    def test_transient_does_not_hide_unqualified_avi(self):
        fn = self.wide_env()
        self.hw.snapshot.return_value.update(mode=[1,255],avi="12280410")
        with self.assertRaisesRegex(RuntimeError, "unqualified"):
            fn()
        self.assertEqual(self.hw.snapshot.call_count,1)
        self.hw.call.assert_not_called()

    def test_repeated_source_change_writes_nothing(self):
        fn = self.wide_env([0,1, 1,2, 2,3, 3,4, 4,5])
        with self.assertRaisesRegex(RuntimeError, "no stable source"):
            fn()
        self.hw.call.assert_not_called()
        self.assertFalse(self.hw.DIRTY.exists())

    def recovery_env(self, irqs):
        fn = self.wide_env(irqs)
        root = self.hw.RUN
        env = fn.__globals__
        owner, route = root/"owned", root/"video-copy"
        owner.write_bytes(b"wide")
        route.write_bytes(self.video)
        out, wire = root/"output", root/"wire"
        out.write_text("disconnected")
        wire.write_text("0")
        env["session"].OWNER = root/"isp"
        env["session"].WIRE = wire
        ctx = patch.dict(env, OWNED=owner, PROJECTION=route, LOOP_OUT=out)
        ctx.start()
        self.addCleanup(ctx.stop)
        return fn

    def test_polled_reacquisition_after_one_irq(self):
        # Real loss with mode restored by the driver's FW_CHECK_MS poll.
        fn = self.recovery_env([349]*4 + [350]*9)
        self.assertEqual(fn(),350)
        self.assertEqual(self.hw.snapshot.call_count,2)
        self.assertEqual(self.hw.call.call_count,2)

    def test_single_irq_without_mode_never_rearms(self):
        fn = self.recovery_env([7]*4 + [8]*9)
        self.hw.quiet.side_effect = [None,None,None,RuntimeError("no stable HDMI timing")]
        with self.assertRaisesRegex(RuntimeError, "no stable HDMI timing"):
            fn()
        self.hw.call.assert_called_once()

    def test_irq_counter_rollback_never_rearms(self):
        fn = self.recovery_env([7]*4 + [2]*9)
        with self.assertRaisesRegex(RuntimeError, "no new HDMI interrupt"):
            fn()
        self.hw.call.assert_called_once()

    def test_one_edge_with_stale_rgb_cannot_repeat(self):
        fn = self.recovery_env([7]*4 + [8]*9)
        self.hw.hardware = Mock(side_effect=[self.hw.ORIGINAL, self.hw.TARGET])
        with self.assertRaisesRegex(RuntimeError, "unqualified"):
            fn()
        self.hw.call.assert_called_once()

    def test_one_edge_with_new_avi_is_refused(self):
        fn = self.recovery_env([7]*4 + [8]*9)
        source = self.hw.snapshot.return_value
        self.hw.snapshot.side_effect = [source,dict(source,avi="12280410")]
        with self.assertRaisesRegex(RuntimeError, "unqualified"):
            fn()
        self.hw.call.assert_called_once()

    def test_verified_firmware_reset_allows_one_rearm(self):
        fn = self.recovery_env([7]*4 + [8,8] + [9]*7)
        self.assertEqual(fn(),9)
        self.assertEqual(self.hw.call.call_count,2)
        self.assertEqual(self.hw.snapshot.call_count,2)
        self.assertTrue(self.hw.DIRTY.is_file())

    def test_relock_during_read_only_requalification(self):
        fn = self.recovery_env([10]*4 + [11]*5 + [12] + [12]*6)
        self.assertEqual(fn(),12)
        self.assertEqual(self.hw.snapshot.call_count,3)
        self.assertEqual(self.hw.call.call_count,2)

    def test_second_loss_is_terminal(self):
        fn = self.recovery_env([7]*4 + [8,8] + [9]*5 + [10,10])
        with self.assertRaisesRegex(RuntimeError, "repeated HDMI"):
            fn()
        self.assertEqual(self.hw.call.call_count,2)

    def test_no_rearm_on_partial_reset(self):
        fn = self.recovery_env([7]*4 + [8,8] + [9]*7)
        self.hw.hardware = Mock(side_effect=[self.hw.ORIGINAL,(0x23,0,0,0x26,0x24,4)])
        with self.assertRaisesRegex(RuntimeError, "unqualified"):
            fn()
        self.hw.call.assert_called_once()

    def test_no_rearm_on_changed_clock(self):
        fn = self.recovery_env([7]*4 + [8,8] + [9]*7)
        self.hw.clock_state = Mock(side_effect=[0xd0,0xd1])
        with self.assertRaisesRegex(RuntimeError, "source changed"):
            fn()
        self.hw.call.assert_called_once()

    def test_no_rearm_on_viewer(self):
        fn = self.recovery_env([7]*4 + [8,8])
        fn.__globals__["session"].WIRE.write_text("1")
        with self.assertRaisesRegex(RuntimeError, "ownership"):
            fn()
        self.hw.call.assert_called_once()

    def test_timeout_without_edge_never_rearms(self):
        fn = self.recovery_env([7]*6)
        self.hw.quiet.side_effect = [None,None,RuntimeError("no stable HDMI timing")]
        with self.assertRaisesRegex(RuntimeError, "no stable HDMI timing"):
            fn()
        self.hw.call.assert_called_once()

    def test_reject_partial_readback_before_loading_module(self):
        fn = self.wide_env()
        self.hw.call.return_value = self.hw.call.return_value.replace("33 00", "23 00")
        with self.assertRaisesRegex(RuntimeError, "readback mismatch"):
            fn()
        self.hw.lt.transfer.assert_not_called()
        self.assertTrue(self.hw.DIRTY.exists())

    def test_reject_late_divider_change(self):
        fn = self.wide_env(divider=0x23)
        with self.assertRaisesRegex(RuntimeError, "wide divider"):
            fn()
        self.hw.call.assert_called_once()
        self.assertTrue(self.hw.DIRTY.exists())

    def test_late_avi_change_is_terminal(self):
        fn = self.wide_env()
        self.hw.lt.transfer.return_value = (bytes([0x33]), bytes([0x55]), bytes.fromhex("12280410"))
        with self.assertRaisesRegex(RuntimeError, "AVI changed"):
            fn()
        self.hw.call.assert_called_once()

    def test_incomplete_reply_is_terminal(self):
        fn = self.wide_env()
        self.hw.call.return_value = "33 00"
        with self.assertRaisesRegex(RuntimeError, "incomplete wide readback"):
            fn()
        self.hw.call.assert_called_once()
        self.hw.lt.transfer.assert_not_called()

    def test_incomplete_transaction_closes_gate(self):
        fn = self.wide_env()
        self.hw.call.side_effect = [OSError("test stop"), ""]
        with self.assertRaisesRegex(OSError,"test stop"):
            fn()
        self.assertEqual(self.hw.call.call_count, 2)
        self.assertEqual(self.hw.call.call_args.args[4:], tuple(self.hw.lt.gate(False)))
        self.assertTrue(self.hw.DIRTY.exists())

    def test_clock_pulse_defers_commit(self):
        fn = self.wide_env()
        self.hw.clock_state = Mock(side_effect=[RuntimeError("unexpected clock state"), 0xd0])
        self.assertEqual(fn(), 7)
        self.assertEqual(self.hw.snapshot.call_count, 2)
        self.hw.call.assert_called_once()

    def test_count_only_dedicated_irq_across_cores(self):
        fn = self.m["bridge_irq"]
        with patch.object(Path,"read_text",return_value="102: 1 2 3 4 chip 3 Edge lt6911c\n"):
            self.assertEqual(fn(), 10)
        with patch.object(Path,"read_text",return_value="102: 1 2 3 4 chip 3 Edge other\n"):
            with self.assertRaisesRegex(RuntimeError, "missing"):
                fn()

    def test_wait_exclusive_retries_until_released(self):
        lockfile = self.hw.RUN / "lock"
        lockfile.write_bytes(b"")
        wait_ex = self.m["wait_exclusive"]
        calls = []
        def fake_flock(fh, op):
            calls.append(op)
            if len(calls) < 3:
                raise BlockingIOError("busy")
        with patch.dict(wait_ex.__wrapped__.__globals__,
                          fcntl=types.SimpleNamespace(flock=fake_flock, LOCK_EX=2, LOCK_NB=4),
                          time=types.SimpleNamespace(monotonic=lambda: 0.0, sleep=Mock())):
            with wait_ex(lockfile, "rb", timeout=1.0):
                pass
        self.assertEqual(len(calls), 3)


if __name__ == "__main__":
    unittest.main()
