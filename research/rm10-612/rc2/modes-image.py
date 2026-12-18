"""Build a local RC2.8 A/B candidate. This tool never deploys an image."""
import argparse
import importlib.util
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
LAB = HERE.parent
spec = importlib.util.spec_from_file_location("slot_image", LAB / "slot-image.py")
slot = importlib.util.module_from_spec(spec)
spec.loader.exec_module(slot)
base = slot.base
require = base.require
RC26 = "79e6705712692620ab190a9249148de81abe78defce0815c05dc13bacbd6c57f"
HEVC = "usr/libexec/rm10/hevc/"
SIZES = ("2304x1440", "1920x1080", "1920x1200", "2560x1440")


def arm(path):
    blob = path.read_bytes()
    require(blob[:6] == b"\x7fELF\x02\x01" and blob[18:20] == b"\xb7\x00", f"Need ARM64 {path}")
    return blob


def image(args):
    target = args.output
    sums = target.with_suffix(".squashfs.sha256")
    require(target.suffix == ".squashfs" and not target.exists() and not sums.exists(), "Need new output")
    require(base.digest(args.source.read_bytes()) == RC26, "Need the verified RC2.6 image")
    parts = {"boot.img", "lt86102d", "rv1126bp-gl-rm10.dtb", "Image", "initramfs-slots.cpio", "resource.img"}
    for line in (args.fit / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split()
        require(name in parts and base.digest((args.fit / name).read_bytes()) == digest, "FIT digest mismatch")
        parts.remove(name)
    require(not parts, "Incomplete slot FIT")
    boot = (args.fit / "boot.img").read_bytes()
    require(b"RM10 boot\0" in boot and b"RM10 development boot" not in boot and
            b"/userdata/system/os" in (args.fit / "initramfs-slots.cpio").read_bytes(), "Need slot boot")
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        entries = base.read_fs(args.source, root / "before")
        epoch = entries["/"][1][0]

        def replace(name, blob):
            kind, attrs, _ = entries[name]
            require(kind == "R", "Unexpected type " + name)
            if name.endswith((".py", "/moonlight")):
                compile(blob, name, "exec")
            entries[name] = kind, attrs, blob

        def add(name, blob=None):
            require(name not in entries, "Already present " + name)
            entries[name] = ("D" if blob is None else "R", [epoch, "755", "0", "0"], blob)

        replace("usr/share/rm10/boot.img", boot)
        replace("usr/bin/lt86102d", arm(args.fit / "lt86102d"))
        release = entries["usr/lib/os-release"][2]
        require(b"VARIANT_ID=hevc612rc26" in release, "Unexpected version")
        replace("usr/lib/os-release", release.replace(b"hevc612rc26", b"hevc612rc28")
                .replace(b"HEVC RC2.6", b"HEVC RC2.8"))
        server = arm(args.server)
        require(b"prizmaaudio" in server and b"rockchiphdmiins" in server, "Missing audio support")
        if args.lan:
            require(b"RM10_LAN" in server and b"Not the active viewer." in server, "Missing LAN policy")
            unit = "usr/lib/systemd/system/rm10-moonlight.service"
            start = b"EnvironmentFile=/userdata/system/rm10-hevc/address\n"
            data = entries[unit][2]
            require(data.count(start) == 1, "Unexpected environment configuration")
            replace(unit, data.replace(start, start + b"EnvironmentFile=-/userdata/system/rm10-hevc/lan\n"))
        replace(HEVC + "rm10-moonlight", server)
        replace(HEVC + "ustreamer", arm(args.capture))
        for name, path in {
            "moonlight": HERE / "control.py",
            "session.py": HERE / "session.py",
            "demand.py": slot.ML / "demand.py",
            "source.py": slot.ML / "source.py",
            "dvbm/ids_stats.py": LAB / "ids_stats.py",
            "dvbm/isp_lab.py": LAB / "isp_lab.py",
        }.items():
            replace(HEVC + name, path.read_bytes())
        for size in SIZES:
            folder = "" if size == SIZES[0] else size + "/"
            if folder:
                add(HEVC + "dvbm/" + size)
            for worker in ("isp-source", "picture", "synth"):
                (add if folder else replace)(HEVC + "dvbm/" + folder + worker,
                                             arm(args.workers / folder / worker))
        extras = slot.SRC / "rm10-extras"
        replace("usr/lib/rm10-extras/rm10extras/system.py", (extras / "rm10extras/system.py").read_bytes())
        for name in ("index.html", "main.js"):
            replace("usr/share/kvmd/web/system/" + name, (extras / "web/system" / name).read_bytes())
        base.write_fs(entries, root / "manifest")
        candidate = root / "rc28.squashfs"
        subprocess.run(["mksquashfs", "-", candidate, "-pf", root / "manifest", "-noappend",
                        "-no-xattrs", "-exit-on-error", "-no-progress", "-comp", "xz",
                        "-b", "131072", "-processors", "4", "-mkfs-time", epoch], check=True)
        require(base.read_fs(candidate, root / "after") == entries, "Round trip failed")
        data = candidate.read_bytes()
        with target.open("xb") as f:
            f.write(data)
        with sums.open("x") as f:
            f.write(base.digest(data) + "  " + target.name + "\n")
        print("Verified", len(entries), "paths", base.digest(data), "boot", base.digest(boot))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for param in ("source", "fit", "workers", "server", "capture", "output"):
        parser.add_argument(param, type=Path)
    parser.add_argument("--lan", action="store_true", help="Support the optional rm10-hevc/lan policy")
    image(parser.parse_args())
