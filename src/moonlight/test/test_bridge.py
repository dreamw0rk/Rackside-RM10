"""No network or hardware required."""

import asyncio
import inspect
import io
import tempfile
import struct
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import deploy
import demand
import source


class FakeSink:
    def __init__(self, frames):
        self.frames = iter(frames)
        self.requests = []

    def __enter__(self):
        return self

    def __exit__(self, *args):
        pass

    def wait_frame(self, key_required):
        self.requests.append(key_required)
        return next(self.frames)


def frame(n, key=False, kind=b"H", age=0):
    return dict(
        data=struct.pack("<IB", n, 1) + kind + b"hevc" + bytes([n % 256]),
        online=True,
        key=key,
        width=1920,
        height=1080,
        encode_begin_ts=99.98,
        encode_end_ts=100 - age,
    )


class Tests(unittest.TestCase):
    def read(self, seq, want, flags=None):
        sink = FakeSink(seq)
        module = types.SimpleNamespace(Memsink=lambda *a, **k: sink)
        with (
            patch.dict(sys.modules, ustreamer=module),
            patch.object(source, "refresh_lease"),
            patch.object(source.time, "monotonic", return_value=100),
            patch.object(source.os, "read", return_value=b""),
        ):
            it = source.read_sink()
            for j, i in enumerate(want):
                au, stamp, video_flags, dma = next(it)
                if flags is not None:
                    self.assertEqual(video_flags, flags[j])
                self.assertEqual((au, stamp, dma), (b"hevc" + bytes([i]), 99980000, 1))
            it.close()
        return sink.requests

    def test_drop_until_key(self):
        seq = [
            frame(1),
            frame(2, True, b"N"),
            frame(3, True, age=0.1),
            frame(4, True),
            frame(5),
        ]
        self.assertEqual(self.read(seq, [4, 5]), [True, True, True, True, False])

    def test_native_switch(self):
        def qhd(n, key=False):
            return dict(frame(n, key), width=2560, height=1440)

        seq = [
            frame(1, True),
            qhd(2),
            qhd(3, True),
            qhd(4),
            dict(frame(5, True), width=3840, height=2160),
            frame(6),
            frame(7, True),
        ]
        self.assertEqual(
            self.read(seq, [1, 3, 4, 7], [1, 3, 2, 1]),
            [True, False, True, False, False, True, True],
        )

    def test_broken_reference(self):
        seq = [frame(1, True), frame(3), frame(4), frame(5, True)]
        self.assertEqual(self.read(seq, [1, 5]), [True, False, True, True])

    def test_serial_wrap(self):
        self.assertEqual(
            self.read([frame(2**32 - 1, True), frame(0)], [255, 0]), [True, False]
        )

    def test_bitrate_lease(self):
        with tempfile.TemporaryDirectory() as temp:
            lease = Path(temp) / "hdmi.lease"
            previous = None
            for kbps in (20000, 40000, 60000, 20000):
                source.publish_lease(lease, kbps)
                raw = lease.read_bytes()
                self.assertEqual(len(raw), 16)
                rate, magic, stamp = struct.unpack("<IIQ", raw)
                self.assertEqual((rate, magic), (kbps, source.LEASE_MAGIC))
                self.assertGreater(stamp, 0)
                self.assertNotEqual(previous, lease.stat().st_ino)
                previous = lease.stat().st_ino
            source.refresh_lease(lease)
            rate, magic, refreshed = struct.unpack("<IIQ", lease.read_bytes())
            self.assertEqual((rate, magic), (20000, source.LEASE_MAGIC))
            self.assertGreaterEqual(refreshed, stamp)
            for kbps in (0, -1, 999, 60001):
                with self.assertRaises(ValueError):
                    source.publish_lease(lease, kbps)
            self.assertEqual(struct.unpack("<II", lease.read_bytes()[:8]), (20000, source.LEASE_MAGIC))

    def test_qhd_rollback(self):
        # Run the exact SSH entry point against temporary files and mock services.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, data in (
                ("/sys/bus/i2c/devices/3-0038/hdmi_out", "disconnected"),
                (
                    "/usr/lib/systemd/system/lt86102d.service",
                    "ExecStart=/usr/sbin/lt86102d -p /userdata/system/kvmd/privacy -w /run/kvmd/ustreamer.sock",
                ),
            ):
                f = root / name.lstrip("/")
                f.parent.mkdir(parents=True, exist_ok=True)
                f.write_text(data)
            (root / "run").mkdir()

            def path(name):
                return root / str(name).lstrip("/")

            def call(action, video=""):
                ns = {}
                exec(inspect.getsource(deploy.remote), ns)
                with (
                    patch.object(source.sys, "argv", ["x", action]),
                    patch.object(
                        source.sys,
                        "stdin",
                        types.SimpleNamespace(
                            buffer=io.BytesIO(struct.pack("<I", 4) + b"\x7fELF")
                        ),
                    ),
                    patch.dict(
                        source.os.environ,
                        SSH_CONNECTION="192.168.0.2 1234 192.168.0.1 22",
                    ),
                    patch("pwd.getpwnam"),
                    patch("time.sleep"),
                    patch("pathlib.Path", side_effect=path),
                    patch("subprocess.check_output", return_value=b""),
                    patch(
                        "subprocess.run",
                        return_value=types.SimpleNamespace(returncode=0, stdout=video),
                    ) as run,
                    patch("builtins.print"),
                ):
                    ns["remote"]()
                    return [tuple(c.args[0]) for c in run.call_args_list]

            drop = path("/run/systemd/system/lt86102d.service.d/70-rm10-qhd.conf")
            with self.assertRaisesRegex(RuntimeError, "No stable"):
                call("qhd")
            self.assertFalse(drop.exists())
            cmds = call(
                "qhd",
                "Active width: 2560\nActive height: 1440\nPixelclock: 241497000 Hz (59.95 frames per second)",
            )
            self.assertEqual(sum(c[0] == "v4l2-ctl" for c in cmds), 3)
            self.assertEqual(cmds[1][0], "systemd-run")
            self.assertIn(("systemctl", "stop", "rm10-qhd-rollback.timer"), cmds)
            self.assertIn(" -Q ", drop.read_text())
            with self.assertRaisesRegex(RuntimeError, "No stable"):
                call(
                    "mac",
                    "Active width: 2560\nActive height: 1440\nPixelclock: 241497000 Hz (59.95 frames per second)",
                )
            self.assertIn(" -Q ", drop.read_text())
            call(
                "mac",
                "Active width: 2304\nActive height: 1440\nPixelclock: 218750000 Hz (59.94 frames per second)",
            )
            self.assertIn(" -M ", drop.read_text())
            call("edid-default")
            self.assertFalse(drop.exists())

    def test_video_backend_selection(self):
        # Read the staged payload from the mock SSH transport, without a board.
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for name in (
                "source.py",
                "demand.py",
                "build/native/ustreamer",
                "build/rm10-moonlight",
                "build/rm10-moonlight-arm-crypto",
            ):
                path = folder / name
                path.parent.mkdir(exist_ok=True, parents=True)
                path.write_bytes(name.encode())
            for opt, suffix in (
                ([], "-arm-crypto"),
                (["--crypto", "portable"], ""),
                (["--crypto", "armv8"], "-arm-crypto"),
            ):
                argv = [
                    "deploy.py",
                    "live",
                    "host",
                    "--identity",
                    "id",
                    "--known-hosts",
                    "known",
                    *opt,
                ]
                with (
                    patch.object(deploy, "root", folder),
                    patch.object(source.sys, "argv", argv),
                    patch("builtins.print"),
                    patch(
                        "subprocess.run",
                        return_value=types.SimpleNamespace(returncode=0),
                    ) as run,
                    self.assertRaises(SystemExit) as exit_status,
                ):
                    deploy.main()
                self.assertEqual(exit_status.exception.code, 0)
                payload = io.BytesIO(run.call_args.kwargs["input"])

                def item():
                    (size,) = struct.unpack("<I", payload.read(4))
                    return payload.read(size)

                self.assertEqual(
                    [item() for _ in range(4)],
                    [
                        b"source.py",
                        b"demand.py",
                        ("build/rm10-moonlight" + suffix).encode(),
                        b"build/native/ustreamer",
                    ],
                )
                self.assertFalse(payload.read())

    def test_remote_is_standalone(self):
        # The deployer sends this single function to python -I over stdin.
        namespace = {}
        with (
            patch.object(source.sys, "argv", ["x", "status"]),
            patch.dict(
                source.os.environ, SSH_CONNECTION="192.168.0.2 1234 192.168.0.1 22"
            ),
            patch("pwd.getpwnam"),
            patch("subprocess.run") as run,
            patch("builtins.print"),
        ):
            exec(inspect.getsource(deploy.remote), namespace)
            namespace["remote"]()
            self.assertEqual(run.call_count, 5)
            for call in run.call_args_list:
                self.assertEqual(call.args[0][:2], ("systemctl", "is-active"))


class MouseTests(unittest.IsolatedAsyncioTestCase):
    def test_edges(self):
        m = demand.Hid()
        self.assertEqual(m.handle(1, 0, 0, 1919, 1079), [bytes.fromhex("0380008000")])
        self.assertEqual(
            m.handle(1, 1919, 1079, 1919, 1079), [bytes.fromhex("037fff7fff")]
        )
        self.assertEqual(m.handle(1, 1300, 2400, 0, 1079), [])
        self.assertEqual(m.handle(1, 200, 100, 400, 200), [bytes.fromhex("0300000000")])
        self.assertEqual(m.handle(2, -3000, 2000, 0, 0), [bytes.fromhex("0380007fff")])
        self.assertEqual(m.handle(2, 0, 0, 0, 0), [])

    def test_native_relative(self):
        m = demand.Hid(False)
        packet = m.handle(2, 600, -205, 0, 0)[0]
        self.assertEqual(packet[:2], bytes([4, 0]))
        pairs = list(struct.iter_unpack(">bb", packet[2:]))
        self.assertEqual([sum(axis) for axis in zip(*pairs)], [600, -205])
        self.assertEqual(m.handle(1, 300, 400, 1919, 1079), [])
        self.assertEqual(m.handle(1, 305, 399, 1919, 1079), [bytes.fromhex("040005ff")])
        m.set_mode(True)
        self.assertEqual(m.handle(2, 1, 0, 0, 0)[0][0], 3)

    def test_geometry(self):
        m = demand.Hid(False)
        self.assertEqual(m.handle(0, 2560, 1440, 0, 0), [])
        self.assertEqual(m.handle(1, 1000, 600, 2559, 1439), [])
        self.assertEqual(
            m.handle(1, 1100, 500, 2559, 1439), [bytes.fromhex("0400649c")]
        )
        self.assertEqual(m.handle(0, 2560, 1440, 0, 0), [])
        self.assertEqual(
            m.handle(1, 1101, 500, 2559, 1439), [bytes.fromhex("04000100")]
        )
        m.handle(0, 1920, 1080, 0, 0)
        self.assertIsNone(m.position)
        self.assertEqual(m.last, (1919, 1079))

    def test_mac_geometry(self):
        m = demand.Hid()
        for w, h in [(2304, 1440), (1920, 1200), (1920, 1080)]:
            m.handle(0, w, h, 0, 0)
            self.assertEqual(m.last, (w - 1, h - 1))
            self.assertEqual(
                m.handle(1, w - 1, h - 1, w - 1, h - 1), [bytes.fromhex("037fff7fff")]
            )

    def test_mouse_sensitivity(self):
        m = demand.Hid()
        m.handle(0, 2560, 1440, 0, 0)
        m.handle(1, 100, 100, 2559, 1439)
        for _ in range(3):
            m.handle(2, 1, -1, 0, 0)
        self.assertAlmostEqual(m.position[0], 104)
        self.assertAlmostEqual(m.position[1], 96)
        self.assertEqual(
            m.handle(1, 2559, 1439, 2559, 1439), [bytes.fromhex("037fff7fff")]
        )
        m.set_mode(False)
        self.assertEqual(m.handle(2, 3, 3, 0, 0), [bytes.fromhex("04000303")])

    def test_mouse_bursts(self):
        m = demand.Hid()
        seq = (
            [(1, 10, 15, 1919, 1079)]
            + [(2, 8, 0, 0, 0)] * 20
            + [
                (3, 272, 1, 0, 0),
                (2, 6, 0, 0, 0),
                (5, 42, 1, 0, 0),
                (2, 10000, 0, 0, 0),
                (2, -100, 0, 0, 0),
            ]
        )
        reports = list(demand.reports(seq, m))
        self.assertEqual([p[0] for _, p in reports], [3, 2, 3, 1, 3])
        self.assertEqual(reports[0][1], demand.Hid().handle(1, 170, 15, 1919, 1079)[0])
        self.assertEqual(m.position, (1819, 15))
        self.assertEqual(len(list(demand.reports(seq[1:21], demand.Hid(False)))), 20)
        self.assertEqual(len(list(demand.reports(seq[:1], demand.Hid()))), 1)

    async def test_partial_event(self):
        reader = asyncio.StreamReader()
        event = demand.EVENT.pack(5, 42, 1, 0, 0)
        reader.feed_data(event[:4])
        it = demand.batches(reader)
        self.assertEqual(list(await it.__anext__()), [])
        reader.feed_data(event[4:])
        self.assertEqual(list(await it.__anext__()), [(5, 42, 1, 0, 0)])
        await it.aclose()

    def test_key_filters_and_repeats(self):
        m = demand.Hid()
        for k in (-1, 0, 84, 116, 142, 272, 32767):
            self.assertEqual(m.handle(5, k, 1, 0, 0), [])
        self.assertFalse(m.handle(5, 42, 2, 0, 0))
        self.assertFalse(m.handle(5, 42, 1, 1, 0))
        for k in (1, 14, 28, 29, 30, 42, 54, 56, 87, 97, 100, 111, 125, 126, 194):
            self.assertFalse(m.handle(5, k, 0, 0, 0))
            self.assertEqual(m.handle(5, k, 1, 0, 0), [bytes([1, 129, 0, k])])
            self.assertFalse(m.handle(5, k, 1, 0, 0))
            self.assertEqual(m.handle(5, k, 0, 0, 0), [bytes([1, 128, 0, k])])
        self.assertFalse(m.release())

    async def test_chord_disconnect(self):
        class FakeSocket:
            closed = False

            def __init__(self):
                self.sent = []

            async def send_bytes(self, b):
                self.sent.append(b)

        ws = FakeSocket()
        reader = asyncio.StreamReader()
        for k in (29, 42, 30, 30):
            reader.feed_data(demand.EVENT.pack(5, k, 1, 0, 0))
        reader.feed_eof()
        with (
            self.assertRaises(asyncio.IncompleteReadError),
            patch("builtins.print") as out,
        ):
            await demand.forward(reader, ws, demand.Hid())
        self.assertEqual(
            ws.sent,
            [bytes([1, 129, 0, k]) for k in (29, 42, 30)]
            + [bytes([1, 128, 0, k]) for k in (30, 42, 29)],
        )
        out.assert_called_once_with(
            "KVMD mouse reports abs/rel/button/wheel", 0, 0, 0, 0, flush=True
        )

    def test_wheel(self):
        m = demand.Hid()
        for i in range(3):
            self.assertEqual(m.handle(4, -30, 30, 0, 0), [])
        self.assertEqual(m.handle(4, -30, 30, 0, 0), [bytes.fromhex("0500ff01")])
        self.assertEqual(m.handle(4, 0, -240, 0, 0), [bytes.fromhex("050000fe")])

    def test_allowlist(self):
        m = demand.Hid()
        for key in (0, 1, 15, 0x10F, 0x115, 0x118, 0x7FFF):
            self.assertEqual(m.handle(3, key, 1, 0, 0), [])
        for key in range(0x110, 0x115):
            self.assertEqual(
                m.handle(3, key, 1, 0, 0), [struct.pack(">BBH", 2, 129, key)]
            )
            self.assertEqual(m.handle(3, key, 1, 0, 0), [])
            self.assertEqual(
                m.handle(3, key, 0, 0, 0), [struct.pack(">BBH", 2, 128, key)]
            )
        self.assertFalse(m.release())

    async def test_drag_disconnect(self):
        class MockKVMD:
            closed = False
            reports = []

            async def send_bytes(self, b):
                self.reports.append(b)

        reader = asyncio.StreamReader()
        for fields in [
            (0, 0, 0, 0, 0),
            (1, 0, 0, 1919, 1079),
            (3, 272, 1, 0, 0),
            (2, 12, 5, 0, 0),
        ]:
            reader.feed_data(demand.EVENT.pack(*fields))
        reader.feed_data(b"x")
        reader.feed_eof()
        with self.assertRaises(asyncio.IncompleteReadError):
            await demand.forward(reader, MockKVMD(), demand.Hid())
        self.assertEqual([s[0] for s in MockKVMD.reports], [3, 2, 3, 2])
        self.assertEqual(MockKVMD.reports[-1], bytes.fromhex("02800110"))


if __name__ == "__main__":
    unittest.main()
