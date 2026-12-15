"""Exercise the actual slot/boot FIT logic against ordinary files in a private directory."""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

REPO = Path(__file__).resolve().parents[2]


def require(ok, note):
    if not ok:
        raise RuntimeError(note)


def harness():
    source = (REPO / "os/package/initramfs-init/src/init.c").read_text()
    # Include only slot state, FIT parser, boot I/O, synchronizer and decision tree.
    code = source[source.index("#include"):source.index("static void say(")]
    code += '''
static void say(const char *fmt, ...) {}
static void fail(const char *what) { _exit(10); }
static char current;
static int lower_mount(const char *image, int quiet) {
    current = image[sizeof(OS_DIR)];
    if ((current!='a' && current!='b') || access(image,F_OK)) return -1;
    unlink(BUNDLED);
    return symlink(current=='a' ? "a.fit" : "b.fit", BUNDLED);
}
static int rootfs_partition(void) {return -1;}
'''
    code += source[source.index("struct state {"):source.index("static void restart(void)")]
    code += 'static void restart(void) {_exit(42);}\n'
    code += source[source.index("static int boot_sync("):source.index("static int text_write(")]
    code += source[source.index("static char other_of("):source.index("#endif", source.index("static void slot_boot("))]
    code += '\nint main(void) {slot_boot(); putchar(current); return 0;}\n'
    code = (code.replace('"/userdata/system/os"', '"userdata/system/os"')
            .replace('"/dev/mmcblk0p3"', '"boot.bin"')
            .replace('"/lower/usr/share/rm10/boot.img"', '"mounted.fit"')
            .replace('umount("/lower")', 'unlink(BUNDLED)')
            .replace('ioctl(out, BLKFLSBUF, 0)', '0'))
    require(all(item not in code for item in ('"/dev/mmcblk0p3"', 'reboot(', 'umount(', 'ioctl(')),
            "Unexpected real platform operation")
    Path("sim.c").write_text(code)
    sp.run(["gcc", "-O2", "-Werror=implicit-function-declaration", "sim.c", "-o", "sim"], check=True)


def extract(image, name):
    return sp.check_output(["unsquashfs", "-cat", image, name])


def check(a, b):
    harness()
    fit = {}
    for letter, image in (("a", a), ("b", b)):
        fit[letter] = extract(image, "usr/share/rm10/boot.img")
        Path(letter + ".fit").write_bytes(fit[letter])
    require(fit["a"] != fit["b"], "Need distinct kernels")
    for path in ("usr/libexec/rm10/os-slot", "usr/libexec/rm10/os-health",
                 "usr/lib/systemd/system/os-trial-guard.service", "usr/lib/systemd/system/os-commit.service"):
        require(extract(a, path) == extract(b, path), "Slot control changed")
    Path("slot").write_bytes(extract(a, "usr/libexec/rm10/os-slot"))
    d = Path("userdata/system/os")
    d.mkdir(parents=True)
    state = d / "state"
    state.write_text("active=a\n")
    (d / "a.squashfs").write_bytes(b"hsqs")
    boot = Path("boot.bin")
    boot.write_bytes(fit["a"].ljust(32 << 20, b"\0"))

    def step(which, chosen):
        out = sp.run(["./sim"], capture_output=True)
        require(out.returncode == (42 if which == "restart" else 0)
                and (which == "restart" or out.stdout.decode() == which), str(out))
        require(boot.read_bytes().startswith(fit[chosen]), "Wrong FIT after " + which)

    def control(active, command, *args):
        env = dict(os.environ, OS_ROOT=str(Path.cwd()), OS_SLOT_BOOTED=active)
        sp.run(["sh", "slot", command, *args], env=env, check=True)

    def install():
        Path("copy").write_bytes(b"hsqs")
        control("a", "install", "copy")

    step("a", "a")
    install()
    step("restart", "b")
    require("tried=0" in state.read_text(), "Kernel swap counted as a trial")
    step("b", "b")
    require("tried=1" in state.read_text(), "Trial not consumed")
    step("restart", "a")
    step("a", "a")
    require("failed=b" in state.read_text(), "Unconfirmed B not rejected")
    print("Unconfirmed B restored the original A FIT")
    install()
    step("restart", "b")
    step("b", "b")
    control("b", "commit")
    step("b", "b")
    control("b", "try")
    step("restart", "a")
    step("a", "a")
    control("a", "commit")
    require(state.read_text().strip() == "active=a", "Rollback state")
    print("Confirmed B and explicit rollback to A passed")
    install()
    Path("b.fit").write_bytes(fit["b"][:4096])
    step("a", "a")
    require("failed=b" in state.read_text(), "Truncated trial accepted")
    print("Truncated B FIT rejected")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Expected base and candidate squashfs paths")
    files = [Path(arg).resolve(strict=True) for arg in sys.argv[1:]]
    require(all(p.is_file() for p in files), "Regular files required")
    with tempfile.TemporaryDirectory() as tmp:
        prior = Path.cwd()
        try:
            os.chdir(tmp)
            check(*files)
        finally:
            os.chdir(prior)
