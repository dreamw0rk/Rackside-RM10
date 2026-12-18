"""Build and verify the Prizma rate-control image offline. Never access a device."""
import argparse
from pathlib import Path
import runpy
import subprocess
import tempfile

modes = runpy.run_path(str(Path(__file__).with_name("modes-image.py")))
base = modes["base"]
require = base.require
RC291 = "69c7e5e1f52ef9bd6d1888ce715cdfe5e40e419cd86351925d18a73aa985e1c1"
RC292 = "479e7a7d0fff7870de6b5e83aa92cfbe8976a72369ad0e30360faa28fe4430a5"


def build(source, workers, target, adaptive=False):
    sums = target.with_suffix(".squashfs.sha256")
    require(target.suffix == ".squashfs" and not target.exists() and not sums.exists(), "Need new output")
    prev, nxt = (2, 3) if adaptive else (1, 2)
    require(base.digest(source.read_bytes()) == (RC292 if adaptive else RC291),
            f"Need verified RC2.9.{prev} LAN")
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        original = base.read_fs(source, root / "before")
        entries = original.copy()
        release = "usr/lib/os-release"
        desc = entries[release][2]
        def tag(version):
            return f"VARIANT_ID=hevc612rc29{version}".encode()
        def label(version):
            return f"HEVC RC2.9.{version}".encode()
        require(tag(prev) in desc and label(prev) in desc, "Unexpected release")
        updates = {release: desc.replace(tag(prev), tag(nxt)).replace(label(prev), label(nxt))}
        for mode in modes["SIZES"]:
            path = modes["HEVC"] + "dvbm/" + ("" if mode == "2304x1440" else mode + "/") + "picture"
            blob = modes["arm"](workers / ("picture-" + mode))
            require(b"rate-%ju.sock" in blob and b"rc:bps_target" in blob, "Missing rate support")
            require((b"DVBM rate kbps=%u level=%u" in blob) == adaptive,
                    "Mismatched rate protocol and image version")
            updates[path] = blob
        require(len({base.digest(b) for b in updates.values()}) == 5, "Duplicate payload")
        for path, blob in updates.items():
            kind, attrs, old = entries[path]
            require(kind == "R" and old != blob, "Unexpected file " + path)
            entries[path] = kind, attrs, blob
        base.write_fs(entries, root / "manifest")
        result = root / f"rc29{nxt}.squashfs"
        subprocess.run(["mksquashfs", "-", result, "-pf", root / "manifest", "-noappend",
                        "-no-xattrs", "-exit-on-error", "-no-progress", "-comp", "xz", "-b",
                        "131072", "-processors", "4", "-mkfs-time", entries["/"][1][0]], check=True)
        after = base.read_fs(result, root / "after")
        require(after == entries, "Round trip failed")
        require({p for p in after if original[p] != after[p]} == updates.keys(), "Unexpected change")
        for path in updates:
            print("Changed", path, base.digest(after[path][2]))
        data = result.read_bytes()
        with target.open("xb") as dest:
            dest.write(data)
        with sums.open("x") as out:
            out.write(base.digest(data) + "  " + target.name + "\n")
        print("Verified", len(after), "paths, same boot", base.digest(after["usr/share/rm10/boot.img"][2]))
        print("Candidate", base.digest(data))


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for key in ("source", "workers", "output"):
        cli.add_argument(key, type=Path)
    cli.add_argument("--adaptive", action="store_true",
                     help="Build RC2.9.3 with v2 workers from verified RC2.9.2")
    args = cli.parse_args()
    build(args.source, args.workers, args.output, args.adaptive)
