"""Build and audit an unsigned Hybrid 2.1.2 root filesystem. No device writes."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

from device import overlay

HERE = Path(__file__).resolve().parent
SEPARATOR = b"#\n# START OF DATA - DO NOT MODIFY\n#\n"
BASE_SHA = "25305086c969dde8d9367445650574bf99a4930723ca916f070b800ffb483f1b"


def digest(blob):
    return hashlib.sha256(blob).hexdigest()


def require(ok, error):
    if not ok:
        raise ValueError(error)


def verify(base, manifest, signature):
    subprocess.run(["openssl", "pkeyutl", "-verify", "-pubin", "-inkey",
                    HERE.parents[1]/"config/release-key.pub.pem", "-rawin",
                    "-in", manifest, "-sigfile", signature], check=True)
    meta = json.loads(manifest.read_bytes())
    require(meta["version"] == "0.27.0" and meta["image"] == "rackside-os-rm10-0.27.0.squashfs"
            and meta["size"] == base.stat().st_size and meta["sha256"] == BASE_SHA
            and digest(base.read_bytes()) == BASE_SHA, "Expected the signed RM10 0.27.0 base")
    return meta


def read_fs(image, pseudo):
    # Linux names may differ only in case. Never unpack onto the host filesystem.
    subprocess.run(["unsquashfs", "-no-progress", "-pf", pseudo, image], check=True)
    header, data = pseudo.read_bytes().split(SEPARATOR, 1)
    files = {}
    for line in header.decode().splitlines():
        name, kind, *args = line.split()
        require(name not in files and kind in ("R", "D", "L", "S"), "Unknown entry " + name)
        blob = None
        if kind == "R":
            size, offset, _ = map(int, args[4:])
            blob = data[offset:offset+size]
            require(len(blob) == size, "Bad file offset")
            args = args[:4]
        files[name] = (kind, args, blob)
    return files


def write_fs(files, path):
    header = []
    data = bytearray()
    for name, (kind, args, blob) in files.items():
        if blob is not None:
            args = [*args, str(len(blob)), str(len(data)), "0"]
            data.extend(blob)
        header.append(" ".join([name, kind, *args]) + "\n")
    with path.open("xb") as f:
        f.write("".join(header).encode())
        f.write(SEPARATOR)
        f.write(data)


def customize(files, meta, build):
    def read(path):
        kind, attrs, blob = files[str(path).lstrip("/")]
        require(kind == "R", "Expected regular file")
        return blob

    epoch = files["/"][1][0]

    def put(path, blob, new=False):
        name = str(path).lstrip("/")
        require(new == (name not in files), "Unexpected path " + name)
        attrs = [epoch, "644", "0", "0"] if new else files[name][1]
        if name.endswith(".py"):
            compile(blob, name, "exec")
        files[name] = ("R", attrs, blob)

    for path, expected in overlay.ORIGINALS.items():
        require(digest(read(path)) == expected, "Source mismatch " + str(path))
    boot = read("usr/share/rm10/boot.img")
    require(len(boot) == meta["boot"]["size"] and digest(boot) == meta["boot"]["sha256"],
            "Kernel does not match the signed manifest")
    config = overlay.configure_rate(read(overlay.CONF).decode())
    needle = '            - "--h264-sink-mode=0660"'
    require(config.count(needle) == 1 and "--raw-sink" not in config, "Unexpected capture config")
    extra = ("--raw-sink=kvmd::hybrid2::raw", "--raw-sink-mode=0660", "--raw-sink-rm")
    config = config.replace(needle, needle + "".join(f'\n            - "{opt}"' for opt in extra))
    put(overlay.CONF, config.encode())
    binary = (build/"native/ustreamer").read_bytes()
    require(binary[:5] == b"\x7fELF\x02" and binary[18:20] == b"\xb7\x00", "Expected ARM64 uStreamer")
    put("usr/bin/ustreamer", binary)
    del files[str(overlay.MEDIA/"server.pyc").lstrip("/")]
    for name in ("server.py", "hybrid.py", "LICENSE.zstd"):
        put(overlay.MEDIA/name, (build/"native"/name).read_bytes(), True)
    for name in overlay.STATIC:
        put(overlay.WEB/name, (build/"web"/name).read_bytes(), name.startswith("hybrid."))
    release = read("usr/lib/os-release")
    require(b"ACCESS_POLICY=2\n" in release, "Unexpected access policy")
    release = release.replace(b'PRETTY_NAME="Rackside OS 0.27.0"',
                              b'PRETTY_NAME="Rackside OS 0.27.0 (local Direct Hybrid 2.1.2)"')
    release = release.replace(b"BUILD_ID=624fe40\n", b"BUILD_ID=624fe40-hybrid212\nVARIANT_ID=hybrid212\n")
    require(b"VARIANT_ID=hybrid212" in release, "Build identifier missing")
    put("usr/lib/os-release", release)
    return epoch


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("base", "manifest", "signature", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--build", type=Path, default=HERE/"build")
    p.add_argument("--scratch", type=Path)
    args = p.parse_args()
    sidecar = args.output.with_suffix(args.output.suffix + ".sha256")
    require(not args.output.exists() and not sidecar.exists(), "Choose new output paths")
    meta = verify(args.base, args.manifest, args.signature)
    with tempfile.TemporaryDirectory(dir=args.scratch) as tmp:
        root = Path(tmp)
        files = read_fs(args.base, root/"base.pseudo")
        epoch = customize(files, meta, args.build)
        write_fs(files, root/"custom.pseudo")
        image = root/"hybrid.squashfs"
        subprocess.run(["mksquashfs", "-", image, "-pf", root/"custom.pseudo",
                        "-noappend", "-no-xattrs", "-exit-on-error", "-no-progress",
                        "-comp", "xz", "-b", "131072", "-processors", "4", "-mkfs-time", epoch],
                       check=True)
        check = read_fs(image, root/"audit.pseudo")
        errors = [k for k in files.keys() | check.keys() if files.get(k) != check.get(k)]
        require(not errors, f"Filesystem changed at {len(errors)} paths: {errors[:6]}")
        blob = image.read_bytes()
        with args.output.open("xb") as f:
            f.write(blob)
        with sidecar.open("x") as f:
            f.write(f"{digest(blob)}  {args.output.name}\n")
        print(f"Verified {len(files)} paths, including boot.img. Unsigned SHA256 {digest(blob)}")


if __name__ == "__main__":
    main()
