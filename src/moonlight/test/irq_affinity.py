"""Volatile IRQ A/B for the four-core Rackside 6.1 RM10. Run on the board."""

import argparse
import ctypes
import json
import os
from pathlib import Path
import struct
import subprocess
import time

# Refuse other interrupt maps, including a kernel with different IRQ numbers.
# Linux interrupt -> GIC ID, driver name, test core.
IRQ = {75: (232, "eth0", 3), 84: (185, "rkcifhw", 1), 108: (161, "21f40000.rkvenc", 2)}
GUARD = "rm10-irq-test-revert"
HEADER = "/dev/shm/kvmd::hybrid2::raw"
ORDER = ("stock", "split", "split", "stock", "split", "stock", "stock", "split")


def path(n, effective=False):
    return Path(f"/proc/irq/{n}") / (
        "effective_affinity_list" if effective else "smp_affinity_list"
    )


def counts():
    data = {}
    for line in Path("/proc/interrupts").read_text().splitlines():
        fields = line.split()
        if not fields or not fields[0].rstrip(":").isdigit():
            continue
        n = int(fields[0].rstrip(":"))
        if n not in IRQ:
            continue
        gic, name, _ = IRQ[n]
        if fields[5:] != ["GICv2", str(gic), "Level", name]:
            raise RuntimeError(f"Unexpected IRQ {n}")
        data[name] = list(map(int, fields[1:5]))
    if len(data) != len(IRQ):
        raise RuntimeError("Missing IRQ")
    return data


def affinity():
    return {
        name: [path(i).read_text().strip(), path(i, True).read_text().strip()]
        for i, (_, name, _) in IRQ.items()
    }


def expected(mode):
    return {
        name: (["0-3", "0"] if mode == "stock" else [str(cpu), str(cpu)])
        for _, name, cpu in IRQ.values()
    }


def guard():
    return (
        subprocess.run(
            ["systemctl", "is-active", "--quiet", GUARD + ".timer"]
        ).returncode
        == 0
    )


def arm():
    counts()
    if guard() or affinity() != expected("stock"):
        raise RuntimeError("Require the verified default IRQ layout and an idle guard")
    # Force CPU0 before restoring the original mask. A broad mask alone may
    # leave a previous target selected. Independent of SSH and the test process.
    undo = "\n".join(f"echo 0 > {path(i)}; echo 0-3 > {path(i)}" for i in IRQ)
    subprocess.run(
        [
            "systemd-run",
            "--collect",
            "--quiet",
            "--unit=" + GUARD,
            "--on-active=300s",
            "--timer-property=AccuracySec=1s",
            "/bin/sh",
            "-c",
            undo,
        ],
        check=True,
    )
    if not guard():
        raise RuntimeError("Rollback timer failed")


def select(mode):
    counts()
    if mode not in ("stock", "split") or not guard():
        raise RuntimeError("Selection needs active rollback timer")
    for i, (_, _, cpu) in IRQ.items():
        if mode == "stock":
            path(i).write_text("0\n")
            path(i).write_text("0-3\n")
        else:
            path(i).write_text(f"{cpu}\n")
    time.sleep(0.15)
    if affinity() != expected(mode):
        raise RuntimeError(f"Unexpected effective IRQ mask {affinity()}")


def restore():
    if guard():
        select("stock")
        subprocess.run(["systemctl", "stop", GUARD + ".timer"], check=True)
    if affinity() != expected("stock"):
        raise RuntimeError("Original IRQ masks not restored")


def snapshot():
    cpu = [
        list(map(int, r.split()[1:9]))
        for r in Path("/proc/stat").read_text().splitlines()
        if r.startswith("cpu")
    ][1:]
    return dict(
        irq=counts(),
        affinity=affinity(),
        cpu=cpu,
        temperature=int(Path("/sys/class/thermal/thermal_zone0/temp").read_text())
        / 1000,
        tx=int(Path("/sys/class/net/eth0/statistics/tx_bytes").read_text()),
        time=time.monotonic(),
    )


def header(fd):
    # v11 AArch64 ABI. Never request bytes at or beyond the 176-byte header.
    d = os.pread(fd, 176, 0)
    if (
        len(d) != 176
        or struct.unpack_from("<QI", d) != (0xCAFEBABECAFEBABE, 11)
        or struct.unpack_from("<II4s", d, 84) != (2304, 1440, b"DHY2")
        or not d[100]
    ):
        raise ValueError("Expected an online 2304x1440 DHY2 v11 sink")
    return d


def observe(seconds):
    if ctypes.sizeof(ctypes.c_longdouble) != 16:
        raise RuntimeError("Unexpected long double size")
    fd = os.open(HEADER, os.O_RDONLY)
    try:
        prev = header(fd)[16:24]
        start = time.monotonic()
        out = []
        while time.monotonic() - start < seconds:
            time.sleep(0.004)
            d = header(fd)
            if prev == d[16:24] or d != header(fd):
                continue
            a, b, c, e = [
                float(ctypes.c_longdouble.from_buffer_copy(d, i).value)
                for i in (112, 128, 144, 160)
            ]
            if not (
                a <= b and b - 0.0015 <= c <= e and -0.002 <= time.monotonic() - e < 0.2
            ):
                continue
            out.append([round((t - start) * 1e6) for t in (a, b, c, e)])
            prev = d[16:24]
        if len(out) < seconds * 45:
            raise RuntimeError("No steady capture, stop test")
        return out
    finally:
        os.close(fd)


def main():
    p = argparse.ArgumentParser()
    p.add_argument(
        "action",
        choices=("status", "arm", "stock", "split", "restore", "check", "live"),
    )
    action = p.parse_args().action
    if Path("/sys/devices/system/cpu/online").read_text().strip() != "0-3":
        raise RuntimeError("Expected 4 online cores")
    if action == "arm":
        arm()
    elif action in ("stock", "split"):
        select(action)
    elif action == "restore":
        restore()
    elif action == "check":
        print(json.dumps(dict(samples=len(observe(1)), guard=guard(), **snapshot())))
        return
    elif action == "live":
        arm()
        try:
            for mode in ORDER:
                select(mode)
                time.sleep(0.8)
                first = snapshot()
                stamps = observe(8)
                last = snapshot()
                if last["affinity"] != expected(mode):
                    raise RuntimeError("IRQ layout changed mid-test")
                print(
                    json.dumps(dict(mode=mode, first=first, last=last, us=stamps)),
                    flush=True,
                )
        finally:
            restore()
        return
    print(json.dumps(dict(guard=guard(), **snapshot())))


if __name__ == "__main__":
    main()
