"""No network or hardware required."""

import inspect
import struct
import sys
import types
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import deploy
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
    def read(self, seq, want):
        sink = FakeSink(seq)
        module = types.SimpleNamespace(Memsink=lambda *a, **k: sink)
        with (
            patch.dict(sys.modules, ustreamer=module),
            patch.object(source.Path, "touch"),
            patch.object(source.time, "monotonic", return_value=100),
            patch.object(source.os, "read", return_value=b""),
        ):
            it = source.read_sink()
            for i in want:
                au, stamp, _, dma = next(it)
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

    def test_broken_reference(self):
        seq = [frame(1, True), frame(3), frame(4), frame(5, True)]
        self.assertEqual(self.read(seq, [1, 5]), [True, False, True, True])

    def test_serial_wrap(self):
        self.assertEqual(
            self.read([frame(2**32 - 1, True), frame(0)], [255, 0]), [True, False]
        )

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


if __name__ == "__main__":
    unittest.main()
