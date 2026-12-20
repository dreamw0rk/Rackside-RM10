"""Build an unsigned slot image from the signed Rackside OS 0.27.0 base."""
import argparse
import importlib.util
from pathlib import Path
import re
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
EXTRA_MODES = ("1920x1080", "1920x1200", "2560x1440")


def check_cpu422(picture):
    # The static library contains an unused literal "libx265.so" for other bit depths.
    # Screen for versioned SONAMEs here. build-line-probe checks DT_NEEDED.
    require(b"NV16 CPU accepted=" in picture and b"NV16 CPU worker unavailable" in picture
            and b"libnuma.so" not in picture and b"libx265.so." not in picture,
            "Rebuild picture with the static CPU Adaptive 4:2:2 encoder")


def check_module_abi(module):
    # RC2.10.1 uses the same release string but lacks PREEMPT.
    expected = b"vermagic=" + REL.encode() + b" SMP preempt mod_unload aarch64\0"
    require(expected in module, "Incorrect module vermagic for PREEMPT kernel")


def bind_rgb_service(source, notes, kernel, module):
    """Keep the runtime kernel and module checks tied to the staged build."""
    require(len(notes) >= 32 and kernel.count(notes) == 1, "Wrong kernel notes for RGB")
    for key, blob in ((b"NOTES", notes), (b"MODULE", module)):
        source, count = re.subn(rb'(?m)^' + key + rb' = "[0-9a-f]{64}"$',
                                key + b' = "' + base.digest(blob).encode() + b'"', source)
        require(count == 1, "Missing or ambiguous RGB identity check")
    return source


def validate_screen_elf(binary):
    require(binary[:6] == b"\x7fELF\x02\x01" and binary[18:20] == b"\xb7\x00",
            "Need AArch64 usr/bin/rm10-screen")
    require(b"ml-pin" in binary and b"screen.json" in binary,
            "Rebuild rm10-screen with Moonlight status and pairing PIN support")
    return binary


def plan_control_assets(rc_dir, screen_unit_path):
    """Return regular files and symlinks added for in-band control and front screen."""
    units = "usr/lib/systemd/system/"
    target = "usr/libexec/rm10/hevc"
    files = {
        target + "/ctl.py": ("755", (rc_dir / "ctl.py").read_bytes()),
        units + "rm10-hevc-ctl.socket": ("644", (rc_dir / "rm10-hevc-ctl.socket").read_bytes()),
        units + "rm10-hevc-ctl.service": ("644", (rc_dir / "rm10-hevc-ctl.service").read_bytes()),
        units + "rm10-screen.service": ("644", screen_unit_path.read_bytes()),
        "usr/lib/udev/rules.d/61-rm10-screen.rules": (
            "644", screen_unit_path.with_name("61-rm10-screen.rules").read_bytes()),
    }
    for key, (_mode, data) in files.items():
        if key.endswith(".py"):
            compile(data, key, "exec")
    links = {
        units + "sockets.target.wants/rm10-hevc-ctl.socket": "../rm10-hevc-ctl.socket",
    }
    return files, links


def load_rgb_bridge():
    rgb_spec = importlib.util.spec_from_file_location("rgb_image", HERE / "rc2/rgb-image.py")
    rgb_mod = importlib.util.module_from_spec(rgb_spec)
    rgb_spec.loader.exec_module(rgb_mod)
    return rgb_mod.bridge()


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
                check_module_abi(path.read_bytes())
            put(key, None if path.is_dir() else path.read_bytes())
        require(sorted(modules) == ["aic8800_bsp.ko", "aic8800_btlpm.ko", "aic8800_fdrv.ko",
                                    "bcmdhd.ko"], "Unexpected kernel module set")
        splitter = (args.fit / "lt86102d").read_bytes()
        require(all(flag in splitter for flag in (b"-Q|-M [-F]|-W|-U|-H", b"/dev/gpiochip4", b"/hdmi.lease")),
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
        screen_unit = HERE.parents[1] / "os/package/rm10-screen/rm10-screen.service"
        ctl_files, ctl_links = plan_control_assets(rc, screen_unit)
        for key, (mode, data) in ctl_files.items():
            replace = key.endswith(("rm10-screen.service", "61-rm10-screen.rules"))
            put(key, data, mode, replace=replace)
            changes_allowed.add(key)
        for key, dest in ctl_links.items():
            parent = str(Path(key).parent)
            if parent not in files:
                put(parent, None)
                changes_allowed.add(parent)
            require(key not in files, "Unexpected socket enable path " + key)
            files[key] = ("S", [epoch, "777", "0", "0", dest], None)
            changes_allowed.add(key)
        if args.screen:
            screen_bin = validate_screen_elf(args.screen.read_bytes())
            put("usr/bin/rm10-screen", screen_bin, "755", replace=True)
            changes_allowed.add("usr/bin/rm10-screen")
        launcher = (rc / "capture.py").read_bytes()
        compile(launcher, "capture.py", "exec")
        put("usr/bin/ustreamer", launcher, "755", replace=True)
        target = "usr/libexec/rm10/hevc"
        put(target, None)
        server = (ML / "build/rm10-moonlight-arm-crypto").read_bytes()
        require(all(flag in server for flag in (b"RM10_LAN", b"Not the active viewer.",
                b"prizmaaudio", b"rockchiphdmiins", b"screen.json", b"/run/rm10-hevc/ctl.sock")),
                "Rebuild Moonlight with LAN, HDMI audio, front screen and board control")
        arm(target + "/rm10-moonlight", ML / "build/rm10-moonlight-arm-crypto")
        arm(target + "/ustreamer", ML / "build/native/ustreamer")
        control = (rc / "control.py").read_bytes()
        compile(control, "moonlight", "exec")
        put(target + "/moonlight", control, "755")
        put(target + "/session.py", (rc / "session.py").read_bytes())
        for name in ["deploy.py", "demand.py", "source.py"]:
            put(target + "/" + name, (ML / name).read_bytes())
        if args.rgb_dir:
            rgb_target = target + "/rgb"
            put(rgb_target, None)
            changes_allowed.add(rgb_target)
            sender_blob = (args.rgb_dir / "sender").read_bytes()
            require(b"session444" in sender_blob, "Need session444 RGB sender")
            for name in ("sender", "grab", "sender-wide", "grab-wide"):
                arm(rgb_target + "/" + name, args.rgb_dir / name)
                changes_allowed.add(rgb_target + "/" + name)
            ko = (args.rgb_dir / "rm10_rgb.ko").read_bytes()
            check_module_abi(ko)
            image_bytes = (args.fit / "Image").read_bytes()
            require(image_bytes in boot, "RGB kernel differs from slot FIT")
            service_py = bind_rgb_service((rc / "rgb-service.py").read_bytes(),
                                          (args.fit / "kernel.notes").read_bytes(), image_bytes, ko)
            put(rgb_target + "/rm10_rgb.ko", ko, "600")
            changes_allowed.add(rgb_target + "/rm10_rgb.ko")
            rgb_scripts = {
                "service.py": service_py,
                "bridge.py": load_rgb_bridge(),
                "lt_read.py": (HERE / "rgb888/lt_read.py").read_bytes(),
            }
            for name, data in rgb_scripts.items():
                put(rgb_target + "/" + name, data, "644")
                changes_allowed.add(rgb_target + "/" + name)
            for name in ("rm10-rgb.service", "rm10-rgb-wide.service"):
                put(units + name, (rc / name).read_bytes(), "644")
                changes_allowed.add(units + name)
        probe = target + "/dvbm"
        put(probe, None)
        license_data = (args.probes / "COPYING.x265").read_bytes()
        require(base.digest(license_data) == "d8afb1bcc7a2cfc603683b168d6987ef0a48e59e0da3693bf55c5d33b67e2b49",
                "Unexpected x265 license")
        put(probe + "/COPYING.x265", license_data)
        pictures = set()
        for mode in ("", *EXTRA_MODES):
            folder = args.probes / mode
            if mode and not folder.exists():
                continue
            dest = probe
            if mode:
                dest += "/" + mode
                put(dest, None)
            picture = (folder / "picture").read_bytes()
            require(b"NV16 applied=" in picture and b"/run/rm10-moonlight/video" in picture
                    and b"DVBM rate kbps=%u level=%u" in picture
                    and b"DVBM start refused last=" in picture
                    and b"DVBM RT priority unavailable" in picture, "Rebuild adaptive picture-probe")
            check_cpu422(picture)
            require(base.digest(picture) not in pictures, "Duplicate picture-probe across modes")
            pictures.add(base.digest(picture))
            for name in ("synth", "picture", "isp-source"):
                arm(dest + "/" + name, folder / name)
        require(len(pictures) in (1, 4), "Incomplete multi-mode worker set")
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
        release = files[os_id][2].replace(b"local Direct Hybrid 2.1.2", b"local 6.12 HEVC RC2.10.3")
        release = release.replace(b"hybrid212", b"hevc612rc2103")
        require(b"VARIANT_ID=hevc612rc2103" in release.splitlines(), "Missing release identifier")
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
    parser.add_argument("--screen", type=Path, help="Optional AArch64 rm10-screen binary replacement")
    parser.add_argument("--rgb-dir", type=Path, help="Optional directory containing RGB 4:4:4 sender/grab/rm10_rgb.ko")
    image(parser.parse_args())
