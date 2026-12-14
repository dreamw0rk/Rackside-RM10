"""Offline IRQ tests. No device access or system configuration."""

import struct
import unittest
from unittest.mock import patch
from pathlib import Path

import irq_affinity as irq
import irq_report


class IrqTest(unittest.TestCase):
    def test_validate_map(self):
        lines = [
            f"{n}: 1 2 3 4 GICv2 {line} Level {name}"
            for n, (line, name, _) in irq.IRQ.items()
        ]
        with patch.object(Path, "read_text", return_value="\n".join(lines)):
            self.assertEqual(irq.counts()["eth0"], [1, 2, 3, 4])
        with patch.object(
            Path, "read_text", return_value="\n".join(lines).replace("rkcifhw", "other")
        ):
            with self.assertRaises(RuntimeError):
                irq.counts()

    def test_no_unguarded_write(self):
        with (
            patch.object(irq, "counts"),
            patch.object(irq, "guard", return_value=False),
            patch.object(Path, "write_text") as write,
        ):
            with self.assertRaises(RuntimeError):
                irq.select("split")
            write.assert_not_called()

    def test_rollback_masks(self):
        with (
            patch.object(irq, "counts"),
            patch.object(irq, "guard", return_value=True),
            patch.object(irq, "affinity", return_value=irq.expected("stock")),
            patch.object(irq.time, "sleep"),
            patch.object(irq.subprocess, "run") as stop,
            patch.object(Path, "write_text", autospec=True) as writes,
        ):
            irq.restore()
            self.assertEqual(
                [x.args for x in writes.call_args_list],
                [(irq.path(i), v) for i in irq.IRQ for v in ("0\n", "0-3\n")],
            )
            stop.assert_called_once_with(
                ["systemctl", "stop", irq.GUARD + ".timer"], check=True
            )

    def test_read_metadata_only(self):
        data = bytearray(176)
        struct.pack_into("<QI", data, 0, 0xCAFEBABECAFEBABE, 11)
        struct.pack_into("<II4s", data, 84, 2304, 1440, b"DHY2")
        data[100] = 1
        with patch.object(irq.os, "pread", return_value=data) as read:
            self.assertEqual(irq.header(7), data)
            read.assert_called_once_with(7, 176, 0)
            data[8] = 0
            with self.assertRaises(ValueError):
                irq.header(7)

    def test_routing_verified_from_counters(self):
        def snap(t):
            return dict(
                affinity=irq.expected("split"),
                irq={
                    name: [t if cpu == k else 0 for k in range(4)]
                    for _, name, cpu in irq.IRQ.values()
                },
                time=t,
                tx=t * 10,
                temperature=65,
                cpu=[[2 * t, 0, 0, 3 * t, 0, 0, 0, 0] for _ in range(4)],
            )

        a, b = snap(1), snap(3)
        self.assertEqual(
            irq_report.board(a, b, "split", True)["cpu_busy_pct"], [40] * 4
        )
        b["irq"]["rkcifhw"] = a["irq"]["rkcifhw"]
        with self.assertRaises(ValueError):
            irq_report.board(a, b, "split", True)
        irq_report.board(a, b, "split", False)
        b["irq"]["eth0"][0] = 1
        with self.assertRaises(ValueError):
            irq_report.board(a, b, "split", False)


if __name__ == "__main__":
    unittest.main()
