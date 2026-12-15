"""Strict qualification and optional short, authenticated Moonlight lab session."""

import subprocess as sp
import time
from pathlib import Path

UNIT = "rm10-rgb444-stream.service"
ARMED = Path("lab-server")
CHILD = {
    "user": "kvmd",
    "group": "kvmd",
    "extra_groups": ["video"],
    "stdin": sp.DEVNULL,
    "stdout": sp.DEVNULL,
}


def stop(lab):
    if not ARMED.exists():
        return
    sp.run(
        ["systemctl", "stop", UNIT],
        stdout=sp.DEVNULL,
        stderr=sp.DEVNULL,
        check=False,
        timeout=10,
    )
    lab.require(
        lab.ctl("show", UNIT, "-p", "ActiveState", "--value").strip()
        in ("inactive", "failed"),
        "lab server still active",
    )
    lab.release_capture()
    lab.require(lab.ready(), "lab worker busy")
    import shutil

    if Path("bench-home").exists():
        shutil.rmtree("bench-home")
    ARMED.unlink()


def select_sender(lab, child, desktop):
    mode, swap = Path("rgb-mode"), Path("rgb-swap")
    lab.require(not mode.is_symlink() and not swap.is_symlink(), "unsafe RGB markers")
    if not mode.exists():
        lab.require(not swap.exists(), "missing DMA mode")
        return "desktop" if desktop else "moonlight"
    lab.require(
        mode.is_file()
        and not desktop
        and lab.TARGET[0] == 0x22
        and all(Path(x).is_file() for x in ("single-open", "measure-moonlight")),
        "DMA requires inline chart and profile 22",
    )
    command = mode.read_text().strip()
    lab.require(command in ("dma", "dma444"), "invalid DMA mode")
    if swap.exists():
        lab.require(swap.is_file(), "invalid swap marker")
        child["env"]["RM10_BGR"] = "1"
    return command


def session(lab, child, desktop=False):
    """Use the same paired Moonlight binary. Do not run ISP, input or web capture."""
    lab.require(
        lab.ready()
        and lab.ctl("show", lab.MOON, "-p", "ActiveState", "--value").strip()
        == "inactive",
        "capture not exclusive",
    )
    command = select_sender(lab, child, desktop)
    ARMED.touch(exist_ok=False)
    try:
        lab.call("cp", "-a", "/userdata/system/rm10-hevc/home", "bench-home")
        lab.call("chmod", "0700", "bench-home")
        lab.call(
            "systemd-run",
            "--quiet",
            "--collect",
            "--unit=" + UNIT,
            "--uid=kvmd",
            "--gid=kvmd",
            "--property=WorkingDirectory=/run/rm10-moonlight/state",
            "--property=EnvironmentFile=/userdata/system/rm10-hevc/address",
            "--setenv=RM10_SOURCE=hdmi",
            "--setenv=RM10_VIDEO=direct",
            "--setenv=RM10_UDP=segments",
            "--setenv=HOME=/run/rm10-rgb-lab/bench-home",
            "--property=LimitCORE=0",
            "--property=UMask=0077",
            "--property=NoNewPrivileges=yes",
            "--property=ProtectSystem=strict",
            "--property=PrivateTmp=yes",
            "--property=ProtectHome=yes",
            "--property=ReadWritePaths=/run/rm10-moonlight/state /run/rm10-rgb-lab/bench-home /dev/shm",
            "--property=RuntimeMaxSec=37",
            "/usr/libexec/rm10/hevc/rm10-moonlight",
        )
        time.sleep(1)
        lab.ctl("is-active", "--quiet", UNIT)
        lab.event("moonlight-444-ready")
        lease = lab.RUN / "state/hdmi.lease"
        until = time.monotonic() + 12
        while time.monotonic() < until and not lease.exists():
            time.sleep(0.025)
        lab.require(lease.exists(), "no paired measurement client")
        with sp.Popen([str(lab.HERE / "sender"), command], **child) as worker:
            try:
                until = time.monotonic() + 21
                while worker.poll() is None:
                    time.sleep(0.8)
                    if worker.poll() is not None:
                        break
                    # Do not touch the bridge's I2C gate during pixel transfer.
                    # Lab mode checks every picture. Desktop checks its preamble.
                    lab.require(time.monotonic() < until, "stream deadline")
            finally:
                if worker.poll() is None:
                    worker.kill()
                worker.wait(timeout=3)
            lab.event("sender-exit", code=worker.returncode)
            lab.require(not worker.returncode, "sender failed")
    finally:
        stop(lab)


def verify(lab, desktop=False):
    child = dict(CHILD, env={"RM10_CONTROL_BITS": str(lab.edge_mask)})
    live = Path("single-open").is_file() and Path("measure-moonlight").is_file()
    lab.require(
        not desktop or (live and lab.TARGET[0] == 0x22), "desktop requires profile 22"
    )
    lab.require(
        lab.ready() and lab.hardware("before-markers") == lab.TARGET, "profile drift"
    )
    if not live:
        lab.require(
            not Path("rgb-mode").exists() and not Path("rgb-swap").exists(),
            "DMA requires live session",
        )
    if live:
        lab.event("live-inline-markers")
        session(lab, child, desktop=desktop)
        lab.require(
            lab.hardware("after-native") == lab.TARGET, "bridge drift after native"
        )
        return
    started = time.monotonic()
    probe = sp.run([str(lab.HERE / "probe"), "rgb"], timeout=14, check=False, **child)
    lab.event(
        "marker-result",
        result=probe.returncode,
        elapsed=round(time.monotonic() - started, 3),
    )
    stable = lab.hardware("after-markers") == lab.TARGET and lab.verified(
        lab.snapshot("after-probe"), (1920, 1080)
    )
    if probe.returncode == 42 and Path("measure-moonlight").is_file():
        lab.event("geometry-only", strict=False, occluded_pixels=6)
        lab.require(stable, "unstable bridge")
    else:
        lab.require(stable and not probe.returncode, "RGB sync qualification failed")
    if Path("measure-moonlight").is_file():
        session(lab, child, desktop=desktop)
