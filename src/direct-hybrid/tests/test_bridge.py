"""No device, camera, or external packages needed."""
import struct
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from device import hybrid


def sample(serial, data, key=False):
    return dict(data=struct.pack("<IB", serial, data == b"H") + data,
                format=hybrid.FMT, online=True, key=key, grab_begin_ts=1.0,
                grab_end_ts=1.016, encode_begin_ts=1.0165, encode_end_ts=1.02)


class BridgeTest(unittest.TestCase):
    def setUp(self):
        self.reader = hybrid.Reader()

    def test_repair_missing_update(self):
        r = self.reader
        self.assertIsNone(r.accept(sample(1,b"N")))
        self.assertTrue(r.accept(sample(2,b"N",True))["key"])
        self.assertEqual(r.accept(sample(3,b"N"))["data"], b"N")
        self.assertIsNone(r.accept(sample(5,b"N")))
        self.assertIsNone(r.accept(sample(6,b"N")))
        self.assertTrue(r.accept(sample(7,b"H",True))["key"])
        self.assertIsNone(r.accept(sample(7,b"")))
        self.assertEqual(r.serial,7)
        self.assertIsNone(r.accept(sample(8,b"")))
        self.assertIsNone(r.serial)
        self.assertIsNone(r.accept(sample(9,b"H")))
        self.assertIsNotNone(r.accept(sample(10,b"N",True)))

    def test_initial_old_key_not_displayed(self):
        from unittest.mock import Mock
        r = self.reader
        r.sink = Mock()
        r.sink.wait_frame.return_value = sample(1,b"N",True)
        with patch.dict(sys.modules, {"ustreamer": Mock()}), patch.object(hybrid.time, "monotonic", return_value=2):
            self.assertIsNone(r.read(True))
            r.sink.wait_frame.assert_called_once_with(key_required=True)
            r.sink.wait_frame.return_value = dict(sample(2,b"N",True),encode_end_ts=1.999)
            self.assertTrue(r.read(True)["key"])

    def test_wrap_and_reopen(self):
        self.reader.accept(sample(0xffffffff,b"H",True))
        self.assertIsNotNone(self.reader.accept(sample(0,b"H")))
        self.reader.close()
        self.assertIsNone(self.reader.accept(sample(1,b"H")))

    def test_timing_header(self):
        f = self.reader.accept(sample(1,b"H",True))
        with patch.object(hybrid.time, "monotonic", return_value=1.022):
            self.assertEqual(struct.unpack("<BB4H",hybrid.timing(f)),(1,1,16000,500,3500,2000))

    def test_reject_incompatible_capture(self):
        for pkt in (sample(1,b"!",True), dict(format=0,data=b"NV12..."), dict(format=hybrid.FMT,data=b"")):
            with self.assertRaises(ValueError):
                self.reader.accept(pkt)


if __name__ == "__main__":
    unittest.main()
