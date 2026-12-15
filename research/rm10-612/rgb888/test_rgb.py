import contextlib
import hashlib
import io
import os
import pathlib
import tempfile
import unittest
import zlib
from unittest.mock import patch

import chart
import export_frame
import lab

P = pathlib.Path


class Test(unittest.TestCase):
    def test_chart(self):
        chart.test()

    def test_export_shifted(self):
        w = chart.W
        cells = b"".join(
            b"".join(bytes(c) * 320 for c in chart.COLORS[i : i + 6]) * 270
            for i in range(0, 24, 6)
        )
        top = (bytes(chart.COLORS[13]) * 2 + bytes(chart.COLORS[16]) * 2) * (
            w * 86 // 4
        )
        bottom = (bytes(chart.COLORS[12]) + bytes(chart.COLORS[14])) * (w * 86 // 2)
        pristine = top + cells[len(top) : -len(bottom)] + bottom
        raw = chart.align(chart.align(pristine, 3 * w - 152, False), 0, True)
        self.assertRaises(ValueError, export_frame.export, raw, "bad", P("."))
        self.assertFalse(P("RM10-1080p60.png").exists())
        report = export_frame.export(raw, hashlib.sha256(raw).hexdigest(), P("."))
        self.assertEqual(report["row_shift"], 152)
        self.assertEqual(P("RM10-1080p60.rgb3").read_bytes(), raw)
        png = P("RM10-1080p60.png").read_bytes()
        off = png.index(b"IDAT")
        size = int.from_bytes(png[off - 4 : off], "big")
        decoded = zlib.decompress(png[off + 4 : off + 4 + size])
        self.assertEqual(
            decoded,
            b"".join(
                b"\0" + pristine[i : i + w * 3] for i in range(0, len(pristine), 3 * w)
            ),
        )
        # A fixed shift cannot repair loss of the one-pixel pattern.
        damaged = raw[: -len(bottom)] + bytes(len(bottom))
        self.assertRaises(ValueError, chart.check, damaged, True)

    def test_recognized_capture_survives_clock_revert(self):
        with (
            patch.object(lab, "ready", return_value=True),
            patch.object(
                lab.sp,
                "run",
                return_value=lab.sp.CompletedProcess([], 0, stdout=b"fixture"),
            ),
            patch.object(chart, "check", return_value={"cells": 24}),
            patch.object(
                lab,
                "snapshot",
                return_value={"wh": (1920, 1080), "lock": 85, "tx": lab.RGB},
            ),
            patch.object(
                lab, "hardware", return_value=lab.ORIGINAL[:1] + lab.TARGET[1:]
            ),
        ):
            with self.assertRaisesRegex(
                RuntimeError, "format changed after chart capture"
            ):
                lab.capture(True)
            self.assertEqual(P("test.rgb").read_bytes(), b"fixture")

    def test_unknown_capture_is_discarded(self):
        with (
            patch.object(lab, "ready", return_value=True),
            patch.object(
                lab.sp,
                "run",
                return_value=lab.sp.CompletedProcess([], 0, stdout=b"fixture"),
            ),
        ):
            with self.assertRaisesRegex(ValueError, "wrong byte count"):
                lab.capture(True)
            self.assertFalse(P("test.rgb").exists())

    def test_marker_session_preserves_active_viewer(self):
        with (
            patch.object(lab, "ready", return_value=False),
            patch.object(lab, "ctl", return_value="active") as ctl,
        ):
            with self.assertRaisesRegex(RuntimeError, "active viewer"):
                lab.run(True, True, marker_test=True)
            self.assertEqual(ctl.call_count, 1)
        self.assertFalse(lab.ACTIVE.exists())

    def test_no_viewer_or_timer(self):
        with (
            patch.object(lab, "ready", return_value=False),
            patch.object(lab, "ctl", return_value="active") as ctl,
        ):
            with self.assertRaisesRegex(RuntimeError, "active viewer"):
                lab.run(True, True)
            self.assertEqual(ctl.call_count, 1)
        with (
            patch.object(lab, "ready", return_value=True),
            patch.object(lab, "ctl", side_effect=["active", "inactive"]) as ctl,
        ):
            with self.assertRaisesRegex(RuntimeError, "rollback timer"):
                lab.run(True, True)
            self.assertEqual(ctl.call_count, 2)
        self.assertFalse(lab.ACTIVE.exists())

    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        prev = os.getcwd()
        os.chdir(self.d.name)
        self.addCleanup(self.d.cleanup)
        self.addCleanup(os.chdir, prev)
        self.c = cd = contextlib.ExitStack()
        self.addCleanup(cd.close)
        cd.enter_context(contextlib.redirect_stdout(io.StringIO()))
        cd.enter_context(patch.object(lab, "DISPLAY", P("service.conf")))
        cd.enter_context(patch.object(lab, "RUN", P(".")))
        cd.enter_context(patch.object(lab, "MOD", P("module")))
        P("video").write_text(lab.PROFILE)

    def arm(self):
        lab.ACTIVE.touch()
        lab.RESET.touch()
        self.c.enter_context(patch.object(lab, "ready", return_value=True))
        self.c.enter_context(patch.object(lab.time, "sleep"))

    def test_dirty_guard(self):
        with patch.object(lab, "call") as call:
            for revert in (True, False):
                with self.assertRaises(RuntimeError):
                    lab.program(revert)
            call.assert_not_called()

    def test_bad_original(self):
        self.arm()
        with (
            patch.object(lab, "call") as call,
            patch.object(lab, "hardware", return_value=(0,) * 5),
        ):
            with self.assertRaises(RuntimeError):
                lab.program()
            call.assert_not_called()
            self.assertFalse(lab.DIRTY.exists())

    def test_clock_guard(self):
        self.arm()
        for value in ("fe400310", "ff000310", "ff400010", "ff400300"):
            with (
                patch.object(
                    lab.lt,
                    "transfer",
                    return_value=[bytes([b]) for b in bytes.fromhex(value)],
                ),
                patch.object(lab, "hardware", return_value=lab.ORIGINAL),
                patch.object(lab, "call") as call,
            ):
                with self.assertRaises(RuntimeError):
                    lab.program(restart_tx=True)
                call.assert_not_called()
                self.assertFalse(lab.DIRTY.exists())

    def test_clock_restart(self):
        self.arm()
        with (
            patch.object(lab, "clock_state", return_value=0x53),
            patch.object(
                lab,
                "hardware",
                side_effect=[
                    lab.ORIGINAL,
                    lab.TARGET[:1] + lab.ORIGINAL[1:],
                    lab.TARGET,
                ],
            ),
            patch.object(lab, "transfer_pairs") as send,
        ):
            lab.program(restart_tx=True)
            self.assertEqual(
                [args.args[0] for args in send.call_args_list],
                [
                    [(0xB041, 0x23)],
                    [(0x900F, 0xDF), (0xB044, 0x13)],
                    [(0x900F, 255), (0xB044, 0x53)],
                    [(0xB81E, 0)],
                    [(0xB81E, 1)],
                    [(0xB81E, 3)],
                    list(zip(lab.REGS[1:], lab.TARGET[1:])),
                ],
            )

    def test_clock_restart_io_error(self):
        self.arm()
        lab.DIRTY.touch()
        with patch.object(lab, "transfer_pairs", side_effect=[OSError(), None]) as send:
            with self.assertRaises(OSError):
                lab.relock(0x5A)
            self.assertEqual(send.call_args.args[0], [(0x900F, 255), (0xB044, 0x5A)])
        with patch.object(
            lab, "transfer_pairs", side_effect=[None, None, OSError(), None]
        ) as send:
            with self.assertRaises(OSError):
                lab.relock(0x5A)
            self.assertEqual(send.call_args.args[0], [(0xB81E, 3)])

    def test_program(self):
        self.arm()
        with (
            patch.object(
                lab, "hardware", side_effect=[lab.ORIGINAL, lab.TARGET, lab.ORIGINAL]
            ),
            patch.object(lab, "call") as call,
        ):
            lab.program()
            self.assertTrue(lab.DIRTY.exists())
            lab.program(True)
            for transfer, values in zip(
                call.call_args_list,
                [
                    [
                        (255, 176),
                        (65, 35),
                        (255, 160),
                        (85, 0),
                        (87, 3),
                        (255, 194),
                        (23, 38),
                        (18, 36),
                    ],
                    [
                        (255, 194),
                        (18, 30),
                        (23, 36),
                        (255, 160),
                        (87, 0),
                        (85, 236),
                        (255, 176),
                        (65, 24),
                    ],
                ],
            ):
                writes = sum([lab.lt.write_pair(*pair) for pair in values], [])
                self.assertEqual(
                    transfer.args[4:],
                    tuple(lab.lt.gate(True) + writes + lab.lt.gate(False)),
                )
            self.assertEqual(call.call_count, 2)

    def test_partial_transfer(self):
        self.arm()
        with (
            patch.object(lab, "hardware", return_value=lab.ORIGINAL),
            patch.object(lab, "call", side_effect=[OSError("write"), None]) as call,
        ):
            with self.assertRaises(OSError):
                lab.program()
            self.assertEqual(call.call_args.args[4:], tuple(lab.lt.gate(False)))
            self.assertTrue(lab.DIRTY.exists())

    def test_readback_mismatch(self):
        self.arm()
        with (
            patch.object(lab, "hardware", return_value=lab.ORIGINAL),
            patch.object(lab, "call"),
        ):
            with self.assertRaises(RuntimeError):
                lab.program()
            self.assertTrue(lab.DIRTY.exists())

    def test_prefix(self):
        v = [
            bytes.fromhex(x) for x in ("3801", "10101018", "00", "ec", "00", "24", "1e")
        ]
        with patch.object(lab.lt, "transfer", return_value=v):
            self.assertEqual(lab.hardware("profile"), lab.ORIGINAL)
            v[0] = bytes.fromhex("3701")
            with self.assertRaises(RuntimeError):
                lab.hardware("profile")

    def test_rollback(self):
        seen = []

        def call(*args, **kw):
            seen.append(args)
            if args[0] == "rmmod":
                lab.MOD.unlink(missing_ok=True)

        def ctl(*args):
            seen.append(args)

        for name, func in [
            ("quiet", lambda *args: None),
            ("ctl", ctl),
            ("call", call),
            ("fmt", lambda: "UYVY8_2X8"),
            ("snapshot", lambda label: {"mode": (1, 1)}),
            ("ready", lambda: True),
            ("program", lambda r: seen.append(("program", r))),
            ("wait", lambda *args: {"tx": lab.NORMAL, "mode": lab.ORIG}),
        ]:
            self.c.enter_context(patch.object(lab, name, func))
        lab.DISPLAY.write_text(lab.SETTINGS)
        markers = [lab.ACTIVE, lab.LOADED, lab.DIRTY, lab.RESET, lab.MOD]
        for p in markers:
            p.touch()
        P("wh.json").write_text("[2304,1440]")
        lab.delayed_restore()
        self.assertFalse(any(p.exists() for p in markers + [lab.DISPLAY]))
        self.assertEqual(
            [x[0] for x in seen],
            [
                "rmmod",
                "program",
                "daemon-reload",
                "insmod",
                "rmmod",
                "restart",
                "v4l2-ctl",
                "start",
                "is-active",
            ],
        )
        self.assertIn(("program", True), seen)
        n = len(seen)
        lab.delayed_restore()
        self.assertEqual(len(seen), n)

    def test_no_foreign_override(self):
        lab.DISPLAY.write_text("other")
        with self.assertRaises(RuntimeError):
            lab.delayed_restore()
        self.assertEqual(lab.DISPLAY.read_text(), "other")

    def emulate(self, fail=None):
        sequence = []
        self.c.enter_context(patch.object(lab.time, "sleep"))
        state = {"mode": lab.ORIG, "tx": lab.NORMAL, "stop": False}

        def ctl(*args, **kwargs):
            sequence.append(args)
            if args == ("stop", lab.MOON):
                state["stop"] = True
            if args == ("start", lab.MOON):
                state["stop"] = False
            return "active" if args[0] == "is-active" else ""

        def w(wh, label, *a):
            sequence.append((label,))
            if label == "known-chart" and fail == "signal-loss":
                raise RuntimeError("lost HDMI lock")
            return dict(
                avi="12280410",
                csc=[0, 0] if state["tx"] == lab.RGB else [0, 236],
                **state,
            )

        def load(on):
            sequence.append(("loading", on))
            if on:
                assert state["tx"] == lab.RGB
                lab.LOADED.touch()
                lab.MOD.touch()

        def cap(rgb):
            sequence.append(("capture", rgb))
            if fail == "unrecognised" and not rgb or fail == "capture-error" and rgb:
                raise ValueError("bad frame")

        def program(rollback=False):
            sequence.append(("program", rollback))
            if not rollback:
                lab.DIRTY.touch()
                if fail == "latched-partial":
                    raise RuntimeError("not writable")
            state["tx"] = lab.NORMAL if rollback or fail == "no-switch" else lab.RGB

        def call(*args, **kw):
            if args[0] == "rmmod":
                lab.MOD.unlink(missing_ok=True)
            return "'RGB3'"

        for name, func in [
            ("quiet", lambda *args: None),
            ("ctl", ctl),
            ("call", call),
            ("fmt", lambda: "RGB888_1X24" if lab.MOD.exists() else "UYVY8_2X8"),
            ("status", lambda: (2304, 1440)),
            ("ready", lambda: True),
            ("load", load),
            ("snapshot", lambda label: w(None, label)),
            ("capture", cap),
            ("program", program),
            (
                "hardware",
                lambda label: (
                    lab.TARGET if label == "physical-active" else lab.ORIGINAL
                ),
            ),
            ("wait", w),
        ]:
            self.c.enter_context(patch.object(lab, name, func))
        orig = P.read_text

        def read(p, *a, **kw):
            if p.name == "hdmi_out":
                return "disconnected"
            if p.name == "rm10_wire":
                return "0"
            return orig(p, *a, **kw)

        self.c.enter_context(patch.object(P, "read_text", read))
        if fail:
            with self.assertRaises((RuntimeError, ValueError)):
                lab.run(True)
        else:
            lab.run(True)
        self.assertEqual(state, {"mode": lab.ORIG, "tx": lab.NORMAL, "stop": False})
        self.assertTrue(
            all(
                not p.exists()
                for p in [
                    lab.DIRTY,
                    lab.ACTIVE,
                    lab.DISPLAY,
                    lab.RESET,
                    lab.LOADED,
                    lab.MOD,
                ]
            )
        )
        self.assertEqual(("capture", True) in sequence, fail in (None, "capture-error"))
        self.assertEqual(
            ("program", False) in sequence, fail not in ("unrecognised", "signal-loss")
        )

    def test_relock_retry(self):
        self.arm()

        def wait(wh, label):
            nonlocal count
            if label == "programmed":
                count += 1
                if count == 2:
                    return dict(tx=lab.RGB, avi="12280410", csc=[0, 0], mode=lab.ORIG)
            return dict(tx=lab.NORMAL, avi="12280410", csc=[0, 236], mode=lab.ORIG)

        count = 0
        with (
            patch.object(lab, "capture") as cap,
            patch.object(
                lab,
                "program",
                side_effect=lambda **kwargs: lab.DIRTY.touch(exist_ok=False),
            ),
            patch.object(
                lab,
                "hardware",
                side_effect=lambda s: (
                    lab.TARGET if s == "physical-active" else lab.ORIGINAL
                ),
            ),
            patch.object(lab, "wait", side_effect=wait),
            patch.object(lab, "clock_state"),
            patch.object(lab, "quiet"),
        ):
            lab.switch_on_chart(True)
            self.assertEqual(count, 2)
            self.assertEqual(cap.call_count, 2)
            self.assertTrue(lab.DIRTY.exists())

    def test_dont_retry_partial_revert(self):
        self.arm()
        values = dict(tx=lab.NORMAL, avi="12280410", csc=[0, 236], mode=lab.ORIG)
        with (
            patch.object(lab, "capture") as cap,
            patch.object(lab, "wait", return_value=values),
            patch.object(
                lab,
                "program",
                side_effect=lambda **kwargs: lab.DIRTY.touch(exist_ok=False),
            ),
            patch.object(lab, "hardware", side_effect=[lab.ORIGINAL, lab.TARGET]),
        ):
            with self.assertRaisesRegex(RuntimeError, "format lost"):
                lab.switch_on_chart(True)
            self.assertEqual(cap.call_count, 1)
            self.assertTrue(lab.DIRTY.exists())

    def test_success(self):
        self.emulate()

    def test_bad_table(self):
        self.emulate("unrecognised")

    def test_partial(self):
        self.emulate("latched-partial")

    def test_no_signal(self):
        self.emulate("signal-loss")

    def test_no_switch(self):
        self.emulate("no-switch")

    def test_bad_frame(self):
        self.emulate("capture-error")


if __name__ == "__main__":
    unittest.main()
