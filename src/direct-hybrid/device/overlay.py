"""Rackside OS 0.27.0: stage a RAM-only Direct Hybrid test, or unmount it."""
import hashlib
import http.client
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import struct
import subprocess
import sys
import time

BASE = Path("/run/rm10-direct-hybrid")
WEB = Path("/usr/share/kvmd/web/share/js/kvm")
MEDIA = Path("/usr/lib/python3.14/site-packages/kvmd/apps/media")
CONF = Path("/usr/lib/kvmd/main.yaml")
DROP = Path("/run/systemd/system/kvmd-media.service.d/88-direct-hybrid.conf")
MOUNTS = [(BASE/"media", MEDIA), (BASE/"web", WEB), (BASE/"main.yaml", CONF)]
NATIVE = ("ustreamer","server.py","hybrid.py","nvt.py","video.py","tiles.so","venc.so","LICENSE.zstd")
STATIC = ("stream.js","stream_media.js","hybrid.js","hybrid.wasm","mouse.js")
SERVICE = """[Service]
SupplementaryGroups=video
DevicePolicy=closed
DeviceAllow=/dev/mpp_service rw
DeviceAllow=/dev/dri/renderD128 rw
DeviceAllow=/dev/dma_heap/system rw
DeviceAllow=/dev/dma_heap/system-uncached rw
"""
ORIGINALS = {
    Path("/usr/bin/ustreamer"): "d92df12b1956592274f3107fb89d298022482f4c4bc2ec3ce4697db02ea324e9",
    WEB/"mouse.js": "a3ca1ac669a46b7ae1d6b6c930c341fa43015943e6f4ae0e8ec9f37daf3b7cbc",
    WEB/"stream.js": "6eee489d1bdb955ff6e582399a18f3fc8ed00b75e1ad050884aa58a0338f5205",
    WEB/"stream_media.js": "ee9fa8ca7c75464160b7d5354cfa702a411e7ea6e0e2862ffbbd467f7d133b04",
    CONF: "fa68b80a7d9eaa4878e5a70de168509ddd735db6ef39f7b855f28d54998d793e",
}


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def run(*cmd):
    subprocess.run(cmd, check=True, timeout=40)


def mounted(target):
    return any(line.split()[4] == str(target) for line in Path("/proc/self/mountinfo").read_text().splitlines())


def check_system():
    check(os.geteuid() == 0 and 'ID=rackside' in Path('/etc/os-release').read_text().splitlines()
          and 'VERSION_ID=0.27.0' in Path('/etc/os-release').read_text().splitlines(),
          "Expected Rackside OS 0.27.0")
    check(b"rockchip,rv1126b" in Path("/proc/device-tree/compatible").read_bytes().split(b"\x00"),
          "Expected RM10 RV1126B")
    check(any(line.startswith("tmpfs /run tmpfs ") for line in Path("/proc/mounts").read_text().splitlines()),
          "Expected /run in RAM")


def preflight():
    check(not os.path.lexists(BASE) and not os.path.lexists(DROP), "Test already staged")
    check(not os.path.lexists("/dev/shm/kvmd::hybrid2::raw"), "Raw sink already in use")
    check(all(not mounted(target) for _, target in MOUNTS), "Unexpected previous mount")
    check((MEDIA/"server.pyc").is_file() and not (MEDIA/"server.py").exists(), "Media package mismatch")
    for path, expected in ORIGINALS.items():
        check(hashlib.sha256(path.read_bytes()).hexdigest() == expected, "Unexpected source: "+str(path))
    for path in [Path("/etc/kvmd/override.yaml"), *Path("/etc/kvmd/override.d").glob("*.yaml")]:
        if path.exists():
            check("--raw-sink" not in path.read_text(), "Custom raw sink configured")
    for service in ("kvmd", "kvmd-media"):
        run("systemctl", "is-active", service)
    check(shutil.disk_usage("/run").free > (24<<20), "Insufficient RAM disk space")


def media_ready(hybrid):
    deadline = time.monotonic()+12
    while time.monotonic() < deadline:
        conn = http.client.HTTPConnection("localhost", timeout=2)
        try:
            conn.sock = socket.socket(socket.AF_UNIX)
            conn.sock.settimeout(2)
            conn.sock.connect("/run/kvmd/media.sock")
            conn.request("GET", "/")
            video = json.loads(conn.getresponse().read(65536))["result"]["media"]["video"]
            if "h264" in video and ("hybrid" in video) == hybrid:
                return
        except (OSError, http.client.HTTPException, ValueError, KeyError):
            pass
        finally:
            conn.close()
        time.sleep(.3)
    raise RuntimeError("Media service did not advertise expected formats")


def restart(hybrid):
    run("systemctl", "daemon-reload")
    run("systemctl", "restart", "kvmd.service", "kvmd-media.service")
    media_ready(hybrid)
    time.sleep(.7)
    for unit in ("kvmd.service", "kvmd-media.service"):
        run("systemctl", "is-active", unit)


def remove(restart_services=True):
    check(BASE.is_dir() and not BASE.is_symlink() and BASE.stat().st_uid == 0, "No active deployment")
    for source, target in reversed(MOUNTS):
        if mounted(target):
            check(os.path.samefile(source, target), "Different mount in use")
            run("umount", str(target))
    if DROP.exists():
        check(DROP.read_text() == SERVICE, "Service settings were changed separately")
        DROP.unlink()
    if restart_services:
        restart(False)
    shutil.rmtree(BASE)
    print("Stock files restored", flush=True)


def configure_rate(text):
    anchor = "    streamer:\n        h264_bitrate:"
    check(text.count(anchor) == 1, "Unexpected streamer config")
    return text.replace(anchor, "    streamer:\n        desired_fps:\n            default: 60\n        h264_bitrate:")


def apply():
    preflight()
    os.umask(0o022)
    BASE.mkdir(mode=0o755)
    changed = False
    try:
        shutil.copytree(MEDIA, BASE/"media")
        shutil.copytree(WEB, BASE/"web")
        for name in (*NATIVE, *STATIC):
            size, = struct.unpack("<I", sys.stdin.buffer.read(4))
            check(0 < size <= 4 << 20, "Bad module size")
            data = sys.stdin.buffer.read(size)
            check(len(data)==size, "Short module")
            if name.endswith(".py"):
                compile(data, name, "exec")
            target = BASE/("media" if name in NATIVE else "web")/name
            target.write_bytes(data)
            target.chmod(0o755 if name == "ustreamer" else 0o644)
        check(not sys.stdin.buffer.read(1), "Trailing bytes")
        needle = '            - "--h264-sink-mode=0660"'
        text = CONF.read_text()
        check(text.count(needle)==1, "Missing uStreamer options")
        text = configure_rate(text)
        check(text.count('"/usr/bin/ustreamer"') == 1, "Unexpected capture path")
        text = text.replace('"/usr/bin/ustreamer"', f'"{BASE}/media/ustreamer"')
        (BASE/"main.yaml").write_text(text.replace(needle, needle + """
            - "--raw-sink=kvmd::hybrid2::raw"
            - "--raw-sink-mode=0660"
            - "--raw-sink-rm" """.rstrip()))
        # Never leave an override on persistent storage, even on power loss.
        DROP.parent.mkdir(mode=0o755, parents=True, exist_ok=True)
        with DROP.open("x") as f:
            f.write(SERVICE)
        for source, target in MOUNTS:
            run("mount", "--bind", str(source), str(target))
            check(os.path.samefile(source,target), "Bind failed")
        changed = True
        restart(True)
    except BaseException:
        remove(changed)
        raise
    print("RAM overlay active. Direct AVC and Hybrid available.", flush=True)


if __name__ == "__main__":
    check_system()
    signal.signal(signal.SIGHUP, signal.SIG_IGN)
    if sys.argv[1] == "apply":
        apply()
    elif sys.argv[1] == "remove":
        remove()
    elif sys.argv[1] == "check":
        preflight()
        media_ready(False)
        print("Ready")
    else:
        raise ValueError("Unknown action")
