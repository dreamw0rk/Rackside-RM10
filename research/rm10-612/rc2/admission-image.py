"""Build the local RC2.9.1 LAN slot image. No board access or deployment."""
import argparse
from pathlib import Path
import runpy
import subprocess
import tempfile

base = runpy.run_path(str(Path(__file__).with_name("modes-image.py")))["base"]
require = base.require
RC28_LAN = "63307e9c0a434c705f4ceb7a5179fd8f898c56b94a4e28714a796edb68418e71"
BOOT28 = "e35d7b7b1ff43d0ee378f9b5bf8c662a8e251ebc3655e195b9857a75ac597497"


def slot_boot(fit):
    parts = ("rv1126bp-gl-rm10.dtb", "Image", "initramfs-slots.cpio", "resource.img")
    expected = set(parts) | {"boot.img", "lt86102d"}
    for row in (fit / "SHA256SUMS").read_text().splitlines():
        digest, name = row.split()
        require(name in expected and base.digest((fit / name).read_bytes()) == digest, "Bad FIT digest")
        expected.remove(name)
    require(not expected, "Incomplete slot FIT")
    boot = (fit / "boot.img").read_bytes()
    require(len(boot) < 32 * 1024 ** 2 and b"RM10 boot\0" in boot and
            b"RM10 development boot" not in boot, "Need A/B boot")
    for part in parts:
        require((fit / part).read_bytes() in boot, "Missing FIT payload " + part)
    require(b"/userdata/system/os" in (fit / parts[2]).read_bytes(), "Not the slot loader")
    kernel = (fit / "Image").read_bytes()
    for marker in (b"rm10_admission", b"rm10_fresh", b"rm10_rearms", b"rm10_modes", b"rm10: rearm seq=", b"retry=%d poll=%d"):
        require(marker in kernel, "Missing kernel guard " + marker.decode())
    return boot


def image(source, fit, target):
    sums = target.with_suffix(".squashfs.sha256")
    require(target.suffix == ".squashfs" and not target.exists() and not sums.exists(), "Need new output")
    require(base.digest(source.read_bytes()) == RC28_LAN, "Need verified RC2.8 LAN")
    boot = slot_boot(fit)
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        entries = base.read_fs(source, root / "before")
        release, kernel = "usr/lib/os-release", "usr/share/rm10/boot.img"
        desc = entries[release][2]
        require(b"VARIANT_ID=hevc612rc28" in desc and b"HEVC RC2.8" in desc, "Wrong release")
        require(base.digest(entries[kernel][2]) == BOOT28, "Unexpected old boot")
        desc = desc.replace(b"hevc612rc28", b"hevc612rc291").replace(b"HEVC RC2.8", b"HEVC RC2.9.1")
        for path, content in ((release, desc), (kernel, boot)):
            kind, attrs, _ = entries[path]
            require(kind == "R", "Unexpected type " + path)
            entries[path] = kind, attrs, content
        base.write_fs(entries, root / "manifest")
        candidate = root / "rc29.squashfs"
        subprocess.run(["mksquashfs", "-", candidate, "-pf", root / "manifest", "-noappend",
                        "-no-xattrs", "-exit-on-error", "-no-progress", "-comp", "xz", "-b",
                        "131072", "-processors", "4", "-mkfs-time", entries["/"][1][0]], check=True)
        require(base.read_fs(candidate, root / "after") == entries, "Round trip failed")
        data = candidate.read_bytes()
        with target.open("xb") as f:
            f.write(data)
        with sums.open("x") as f:
            f.write(base.digest(data) + "  " + target.name + "\n")
        print("Verified", len(entries), "paths", base.digest(data), "boot", base.digest(boot))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    for param in ("source", "fit", "output"):
        parser.add_argument(param, type=Path)
    args = parser.parse_args()
    image(args.source, args.fit, args.output)
