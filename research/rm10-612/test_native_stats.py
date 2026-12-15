"""Synthetic fence, publication and partial UDP failure cases."""

from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase

from native_stats import read_probe, udp_times

TRACE = """crop 448 5 OK
refresh 704 18
v 1 2 4 125 4210
t 1 100 107 109 117 120
u 1 128 129 131 4900 0
done
"""


class NativeTrace(TestCase):
    def parse(self, text):
        with TemporaryDirectory() as temp:
            path = Path(temp) / "synthetic.rows"
            path.write_text(text)
            return read_probe(path, 17)

    def test_checked(self):
        t, u, v, refresh = self.parse(TRACE)
        self.assertTrue(refresh)
        self.assertLess(t[1][3], t[1][4])
        self.assertLess(v[1][2], u[1][1])

    def test_before_fence(self):
        with self.assertRaises(ValueError):
            self.parse(TRACE.replace("125", "123"))

    def test_before_validation(self):
        with self.assertRaises(ValueError):
            self.parse(TRACE.replace("125", "130"))

    def test_missing_validation(self):
        with self.assertRaises(ValueError):
            self.parse(TRACE.replace("v 1 2 4 125 4210\n", ""))

    def test_split_key(self):
        with self.assertRaises(ValueError):
            self.parse(TRACE.replace("4900 0", "4900 1"))

    def test_tail(self):
        head = [(2, 100, 21, 1, 0), (3, 110, 28, 0, 0)]
        self.assertEqual(udp_times(head, [(2, 100, 26, 2, 0)]), {2: 26, 3: 28})
        self.assertNotIn(2, udp_times(head, []))
        for tail in ((2, 101, 26, 2, 0), (2, 100, 20, 2, 0), (3, 110, 30, 2, 0)):
            with self.assertRaises(ValueError):
                udp_times(head, [tail])


class DirectDmaTrace(TestCase):
    trace = TRACE.replace("v 1 2 4", "w 1 110 0 116 0 1 0 1\nv 1 0 0")

    def parse(self, data, mode=22):
        with TemporaryDirectory() as temp:
            path = Path(temp) / "dma.rows"
            path.write_text(data)
            hardware = {}
            read_probe(path, mode, hardware)
            return hardware

    def test_meter_before_frame_end(self):
        hw = self.parse(self.trace)
        self.assertEqual(hw[1][:3], [110, 0, 116])

    def test_no_software_substitute(self):
        with self.assertRaises(ValueError):
            self.parse(TRACE)

    def test_reject_copy(self):
        with self.assertRaises(ValueError):
            self.parse(self.trace.replace("v 1 0 0", "v 1 2 4"))

    def test_finish_after_result(self):
        with self.assertRaises(ValueError):
            self.parse(self.trace.replace("116", "118"))

    def test_bad_status_and_retries(self):
        for result in ("0 1 1 1", "0 0 0 1", "0 1 0 2"):
            with self.assertRaises(ValueError):
                self.parse(self.trace.replace("0 1 0 1", result))

    def test_no_continuous_path_without_proof(self):
        with self.assertRaises(ValueError):
            self.parse(self.trace, 21)
