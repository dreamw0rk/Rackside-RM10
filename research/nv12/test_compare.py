"""Offline tests. No access to a KVM and no real screenshots."""
import io
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

import numpy as np

import capture
import compare


def frame(data, index=0, raw=False, stride=32):
    return dict(width=32, height=16, format=compare.NV12 if raw else compare.AVC,
                stride=stride if raw else 0, online=True, key=not raw and index == 0,
                grab_begin_ts=1+index/30, grab_end_ts=1.01+index/30, data=data)


def pack(packets, sources):
    buf = io.BytesIO()
    capture.emit(packets, sources, buf)
    buf.seek(0)
    return buf


def sequence():
    src = bytes([35, 205]*256 + [128]*256)
    avc = subprocess.check_output([
        "ffmpeg", "-v", "error", "-f", "rawvideo", "-s", "32x16", "-pix_fmt", "nv12",
        "-i", "-", "-c:v", "libx264", "-profile:v", "baseline", "-threads", "1",
        "-x264-params", "scenecut=0:bframes=0", "-f", "h264", "-"
    ], input=src*4)
    sizes = json.loads(subprocess.check_output([
        "ffprobe", "-v", "error", "-f", "h264", "-show_entries", "packet=size", "-of", "json", "-"
    ], input=avc))["packets"]
    packets = []
    for i, p in enumerate(sizes):
        n = int(p["size"])
        packets.append(frame(avc[:n], i))
        avc = avc[n:]
    return packets, {i: frame(src, i, True) for i in (0, 3)}


class TestCompare(unittest.TestCase):
    def test_strided_planes(self):
        padded = (b"x"*32 + b"padding!") * 24
        _, _, sources = compare.read_capture(pack([frame(b"packet")], {0: frame(padded, 0, True, 40)}))
        self.assertEqual(sources[0], b"x"*768)

    def test_reject_wrong_frame(self):
        for changes in [dict(grab_begin_ts=2), dict(grab_end_ts=2), dict(online=False),
                        dict(format=compare.AVC), dict(stride=33), dict(height=18)]:
            src = frame(bytes(768), raw=True)
            src.update(changes)
            with self.assertRaises(ValueError):
                compare.read_capture(pack([frame(b"packet")], {0: src}))

    def test_truncated(self):
        buf = pack([frame(b"packet")], {0: frame(bytes(768), raw=True)})
        with self.assertRaisesRegex(ValueError, "Truncated"):
            compare.read_capture(io.BytesIO(buf.getvalue()[:-1]))

    def test_edges(self):
        y = np.array([[0, 1, 255, 255], [0, 1, 255, 255]], dtype=np.int16)
        self.assertEqual(compare.edge_mask(y).tolist(), [[False, True, True, False]]*2)
        src = y.astype(np.uint8).tobytes() + bytes([128])*4
        result = compare.measure(src, src, 4, 2)
        self.assertIsNone(result["Y"]["psnr_db"])
        self.assertEqual(result["edges"]["mae"], 0)
        result = compare.measure(src, bytes(12), 4, 2)
        self.assertEqual(result["edges"]["abs_ge_5_pct"], 50)
        self.assertEqual(result["Y"]["max"], 255)

    def test_round_trip(self):
        packets, sources = sequence()
        with tempfile.TemporaryDirectory() as folder:
            data = Path(folder)/"capture"
            data.write_bytes(pack(packets, sources).getvalue())
            output = Path(folder)/"out"
            report = compare.compare(data, output)
            self.assertEqual([f["type"] for f in report["frames"]], ["IDR", "P"])
            self.assertIn("data:image/png;base64,", (output/"compare.html").read_text())
            self.assertEqual((output/"frame-003.nv12").read_bytes(), sources[3]["data"])

    def test_missing_reference_rejected(self):
        packets, _ = sequence()
        del packets[1]
        with self.assertRaisesRegex(ValueError, "Missing reference"):
            compare.decode(b"".join(p["data"] for p in packets),
                           list(map(capture.meta, packets)), [0, 2])

    def test_restore_after_failure(self):
        with tempfile.TemporaryDirectory() as folder:
            override = Path(folder)/"test.yaml"
            shm = Path(folder)
            (shm/capture.H264).touch()
            actions = []

            def service(action):
                actions.append(action)
                if action == "restart":
                    if override.exists():
                        self.assertIn("--raw-sink-mode=0600", override.read_text())
                        (shm/capture.RAW).touch()
                    else:
                        (shm/capture.RAW).unlink()

            with mock.patch.multiple(capture, OVERRIDE=override, SHM=shm, service=service), \
                 mock.patch.object(capture, "check_device"), mock.patch("signal.signal"), \
                 mock.patch("time.sleep"), self.assertRaisesRegex(ValueError, "no pair"):
                with capture.temporary_sink():
                    self.assertFalse(override.exists())
                    raise ValueError("no pair")
            self.assertEqual(actions, ["restart", "restart", "is-active"])
            self.assertFalse(override.exists())
            self.assertFalse((shm/capture.RAW).exists())


if __name__ == "__main__":
    unittest.main()
