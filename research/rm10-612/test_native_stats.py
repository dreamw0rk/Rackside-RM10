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


class PhysicalIspTrace(TestCase):
    def parse(self, frames, *, irq=140, src=772, read=735, held=0, tag=0, jobs=()):
        rows = list(jobs)
        for i, frame in enumerate(frames, 1):
            epoch = 100 * i
            isp = (1 << 27) | (((frame + tag) & 255) << 16) | src
            counters = (read << 16) | src
            rows.extend([
                f"w {i} {epoch+5} 0 {epoch+80} {held} 9 0 1",
                f"h {i} {frame} 22 {0xd2100 | frame} 0 0 {i%4} {epoch+irq-100} {isp} {counters}",
                f"t {i} {epoch} {epoch+5} {epoch+5} 0 {epoch+78}",
            ])
        with TemporaryDirectory() as temp:
            path = Path(temp) / "physical.rows"
            path.write_text("\n".join(rows + ["done"]))
            return read_probe(path, 23, local=True)

    def test_wrap(self):
        self.assertEqual(len(self.parse([254, 255, 0, 1])[0]), 4)
        with self.assertRaisesRegex(ValueError, "discontinuity"):
            self.parse([254, 255, 1])

    def test_no_software_gate(self):
        with self.assertRaisesRegex(ValueError, "overlap"):
            self.parse([1], held=1)

    def test_midframe(self):
        for params in (dict(irq=179), dict(tag=1), dict(read=801), dict(read=16383),
                       dict(src=16383), dict(read=0)):
            with self.subTest(params=params), self.assertRaises(ValueError):
                self.parse([1], **params)


    def test_schedule(self):
        first = "a 1 70 88 90 91 183 134 139 182 4 22 1 0 0"
        second = "a 2 69 190 191 192 285 242 243 284 5 22 2 0 1"
        self.parse([4, 5], jobs=[first, second])
        self.parse([4], jobs=[first, second])
        for bad in (first[:-1] + "1", first[:-3] + "1048576 0", first.replace("22 1", "22 0"),
                    first.replace("182 4", "175 4"), first.replace("134 139", "139 134")):
            with self.assertRaises(ValueError):
                self.parse([4], jobs=[bad])
