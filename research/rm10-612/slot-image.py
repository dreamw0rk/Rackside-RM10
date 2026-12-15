"""Build an unsigned slot image from the signed Rackside OS 0.27.0 base."""
import argparse
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1] / "src"
HYBRID = SRC / "direct-hybrid"
ML = SRC / "moonlight"
sys.path.insert(0, str(HYBRID))
spec = importlib.util.spec_from_file_location("hybrid_image", HYBRID / "build-image.py")
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)
require = base.require
REL = "6.12.69-rm10-slice1"


def image(args):
    meta = base.verify(args.base, args.manifest, args.signature)
    parts = {"boot.img", "Image", "rv1126bp-gl-rm10.dtb", "initramfs-slots.cpio", "resource.img", "lt86102d"}
    for line in (args.fit / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split()
        require(name in parts and base.digest((args.fit / name).read_bytes()) == digest,
                "FIT digest mismatch")
        parts.remove(name)
    require(not parts, "Missing FIT checksums")
    sidecar = args.output.with_suffix(".squashfs.sha256")
    require(args.output.suffix == ".squashfs" and not args.output.exists()
            and not sidecar.exists(), "Need a new squashfs path")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        files = base.read_fs(args.base, root / "base.pseudo")
        epoch = base.customize(files, meta, HYBRID / "build")
        original = files.copy()

        def put(key, data, mode="644", *, replace=False):
            require((key in files) == replace, "Unexpected path " + key)
            require(not replace or files[key][0] == "R", "Expected regular file")
            if data is None:
                files[key] = ("D", [epoch, "755", "0", "0"], None)
            else:
                if key.endswith(".py") or key.endswith("/moonlight"):
                    compile(data, key, "exec")
                files[key] = ("R", [epoch, mode, "0", "0"], data)

        def arm(key, path, *, replace=False):
            binary = path.read_bytes()
            require(binary[:6] == b"\x7fELF\x02\x01" and binary[18:20] == b"\xb7\x00",
                    "Need AArch64 " + key)
            put(key, binary, "755", replace=replace)

        boot = (args.fit / "boot.img").read_bytes()
        require(boot[:4] == bytes.fromhex("d00dfeed") and 0 < len(boot) < 33554432,
                "Invalid boot FIT")
        require(b"/dev/mmcblk0p3" in (args.fit / "initramfs-slots.cpio").read_bytes(),
                "Missing A/B init")
        dtb = (args.fit / "rv1126bp-gl-rm10.dtb").read_bytes()
        require(b"rm10.trial" not in dtb and b"systemd.mask" not in dtb,
                "Unexpected diagnostic DTB")
        put("usr/share/rm10/boot.img", boot, replace=True)
        prefix = "usr/lib/modules/"
        old = [k for k in files if k.startswith(prefix)]
        require(old and all(k.split("/")[3] == "6.1.172" for k in old), "Unknown module tree")
        for name in old:
            del files[name]
        tree = args.modules / prefix / REL
        require((tree / "modules.dep").is_file(), "Missing module dependencies")
        modules = []
        for path in [tree, *sorted(tree.rglob("*"))]:
            require(not path.is_symlink() and (path.is_dir() or path.is_file()), "Invalid module entry")
            key = str(path.relative_to(args.modules))
            if path.suffix == ".ko":
                modules.append(path.name)
                # modinfo and depmod already ran in the ARM64 staging container.
                require(b"vermagic=" + REL.encode() + b" " in path.read_bytes(), "Incorrect vermagic")
            put(key, None if path.is_dir() else path.read_bytes())
        require(sorted(modules) == ["aic8800_bsp.ko", "aic8800_btlpm.ko", "aic8800_fdrv.ko",
                                    "bcmdhd.ko"], "Unexpected kernel module set")
        splitter = (args.fit / "lt86102d").read_bytes()
        require(all(flag in splitter for flag in (b"-Q|-M [-F]|-W|-H", b"/dev/gpiochip4", b"/hdmi.lease")),
                "Rebuild lt86102d with EDID options, RM10_GPIO_CDEV and RM10_MOONLIGHT")
        arm("usr/bin/lt86102d", args.fit / "lt86102d", replace=True)
        service = "usr/lib/systemd/system/lt86102d.service"
        cmd = b"ExecStart=/usr/sbin/lt86102d -p /userdata/system/kvmd/privacy -w /run/kvmd/ustreamer.sock\n"
        data = files[service][2]
        require(data.count(cmd) == 1, "Unknown HDMI daemon options")
        require(data.count(b"[Unit]\n") == 1, "Unexpected HDMI unit")
        data = data.replace(b"[Unit]\n", b"[Unit]\nRequiresMountsFor=/userdata\nAfter=kvmd-state.service\n")
        put(service, data.replace(cmd, b"ExecStart=/usr/libexec/rm10/hevc/moonlight display\n"), replace=True)
        rc = HERE / "rc2"
        units = "usr/lib/systemd/system/"
        services = {"rm10-hevc-setup", "rm10-moonlight", "rm10-ml-demand", "rm10-isp"}
        changes_allowed = {units + name + ".service" for name in services}
        for key in sorted(changes_allowed):
            put(key, (rc / Path(key).name).read_bytes())
        link = units + "multi-user.target.wants/rm10-moonlight.service"
        require(link not in files and str(Path(link).parent) in files, "Unexpected autostart path")
        files[link] = ("S", [epoch, "777", "0", "0", "../rm10-moonlight.service"], None)
        changes_allowed.add(link)
        launcher = (rc / "capture.py").read_bytes()
        compile(launcher, "capture.py", "exec")
        put("usr/bin/ustreamer", launcher, "755", replace=True)
        target = "usr/libexec/rm10/hevc"
        put(target, None)
        arm(target + "/rm10-moonlight", ML / "build/rm10-moonlight-arm-crypto")
        arm(target + "/ustreamer", ML / "build/native/ustreamer")
        control = (rc / "control.py").read_bytes()
        compile(control, "moonlight", "exec")
        put(target + "/moonlight", control, "755")
        put(target + "/session.py", (rc / "session.py").read_bytes())
        for name in ["deploy.py", "demand.py", "source.py"]:
            put(target + "/" + name, (ML / name).read_bytes())
        probe = target + "/dvbm"
        put(probe, None)
        picture = (args.probes / "picture").read_bytes()
        require(b"NV16 applied=" in picture and b"/run/rm10-moonlight/video" in picture,
                "Rebuild picture-probe with RM10_HEVC_ADAPTIVE=1")
        for name in ["synth", "picture", "isp-source"]:
            arm(probe + "/" + name, args.probes / name)
        for name in ["line_lab", "picture_lab", "online_lab", "isp_lab", "ids_stats", "isp_stats"]:
            put(probe + "/" + name + ".py", (HERE / (name + ".py")).read_bytes())
        # Replace only the five files matching the authenticated System page
        # and its restricted helper in the pinned Rackside base.
        extras = SRC / "rm10-extras"
        for source, dest, digest in (
            ("helpers/sys-apply", "usr/libexec/rm10-extras/sys-apply", "1435d03429088e15595009e94ede6ee1f7e616fb279ef1fe8ab714c03ae13cf1"),
            ("rm10extras/system.py", "usr/lib/rm10-extras/rm10extras/system.py", "88d7630d1e52e4d3fc5b08c23d634c24530a7c8e5cb81f0b885e1448051e58be"),
            ("web/system/index.html", "usr/share/kvmd/web/system/index.html", "f09d4100aba85f2f4f3ef9e4c436b895c1a99dd67ca2c188ae4b330319bf65a4"),
            ("web/system/main.js", "usr/share/kvmd/web/system/main.js", "4f6a51759c4ab85065c1cd8e551d1f687a9e371a4c119c6ca2699242053709cd"),
            ("web/system/system.css", "usr/share/kvmd/web/system/system.css", "f228c1818f5d8978818d7dac980032250c7c3451bdac8a5df332d3535d7e2602"),
        ):
            require(base.digest(files[dest][2]) == digest, "Unknown system page " + dest)
            put(dest, (extras / source).read_bytes(), files[dest][1][1], replace=True)
            changes_allowed.add(dest)
        import video_ui
        for page in video_ui.BASE:
            dest = "usr/share/kvmd/web/" + page
            put(dest, video_ui.render(page, files[dest][2]), files[dest][1][1], replace=True)
            changes_allowed.add(dest)
        os_id = "usr/lib/os-release"
        release = files[os_id][2].replace(b"local Direct Hybrid 2.1.2", b"local 6.12 HEVC RC2.4")
        release = release.replace(b"hybrid212", b"hevc612rc24")
        require(b"VARIANT_ID=hevc612rc24" in release, "Missing release identifier")
        put(os_id, release, replace=True)
        # Only the specified modules, boot, identity and applications may differ from Hybrid.
        changes = {k for k in files.keys() | original.keys() if files.get(k) != original.get(k)}
        require(all(k in changes_allowed or k.startswith((prefix, target + "/")) or k in {
            "usr/share/rm10/boot.img", "usr/bin/lt86102d", "usr/bin/ustreamer",
            service, os_id, target} for k in changes), "Unexpected changes to base OS")
        base.write_fs(files, root / "out.pseudo")
        output = root / "rc.squashfs"
        subprocess.run(["mksquashfs", "-", output, "-pf", root / "out.pseudo", "-noappend",
                        "-no-xattrs", "-exit-on-error", "-no-progress", "-comp", "xz",
                        "-b", "131072", "-processors", "4", "-mkfs-time", epoch], check=True)
        audit = base.read_fs(output, root / "audit.pseudo")
        errors = [k for k in files.keys() | audit.keys() if files.get(k) != audit.get(k)]
        require(not errors, f"Round-trip mismatch {errors[:6]}")
        data = output.read_bytes()
        with args.output.open("xb") as f:
            f.write(data)
        with sidecar.open("x") as f:
            f.write(f"{base.digest(data)}  {args.output.name}\n")
        print("Verified", len(files), "paths, boot FIT", base.digest(boot))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("base", "manifest", "signature", "fit", "modules", "probes", "output"):
        parser.add_argument(field, type=Path)
    image(parser.parse_args())
