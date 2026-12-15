#!/bin/bash
# ARM64 Debian. Deliberately contains no block device write or reboot command.
set -euo pipefail
base=$(cd "$(dirname "$0")"/../.. && pwd)
b="$base/os/board/rm10"
kernel=$(realpath "${1:?configured and built 6.12 source directory}")
out=$(realpath "${2:?empty staging directory}")
cd "$out"
test ! -e initramfs
mkdir initramfs
cp "$kernel/arch/arm64/boot/Image" .
dtb=rv1126bp-gl-rm10.dtb
cp "$kernel/arch/arm64/boot/dts/rockchip/$dtb" .
test "$(cat "$kernel/include/config/kernel.release")" = 6.12.69-rm10-slice1
for option in HWSPINLOCK_ROCKCHIP ROCKCHIP_MPP_RKVENC2 VIDEO_LT6911C VIDEO_ROCKCHIP_CIF DWMAC_ROCKCHIP USB_CONFIGFS_F_HID SQUASHFS_XZ BLK_DEV_LOOP OVERLAY_FS BLK_DEV_INITRD; do
    grep -qx "CONFIG_${option}=y" "$kernel/.config"
done
grep -qx CONFIG_PANIC_TIMEOUT=10 "$kernel/.config"
# The optional 2h capture uses a separate 140-minute deadman.
guard=1200
extra=
case ${RM10_LAB_SOAK:-0} in
    0) ;;
    1) test "${RM10_LAB_IDS:-0}" = 1
       guard=8400
       extra=" rm10.soak=8400" ;;
    *) echo "Expected RM10_LAB_SOAK=0 or 1" >&2; exit 1 ;;
esac
fdtput -t s "$dtb" /chosen bootargs "$(fdtget "$dtb" /chosen bootargs) panic=10 rm10.trial=612 systemd.mask=wpa_supplicant@wlan0.service$extra"
# Development init uses a read-only squashfs and a RAM overlay. Never compile
# SLOTS here, since that enables writes to boot and OS slot selection.
python3 - "$base/os/package/initramfs-init/src/init.c" "$guard" <<'PY'
import sys
from pathlib import Path
s = Path(sys.argv[1]).read_text()
assert s.count('"/userdata/system/rootfs.squashfs"') == 1
s = s.replace('"/userdata/system/rootfs.squashfs"', '"/userdata/system/os/a.squashfs"')
hook = 'mkdir("/newroot/userdata", 0755);'
assert s.count(hook)==1
s = s.replace(hook, r"""
    /* Mount the cdev port over the original binary for this boot only. */
    if (mount("/lt86102d", "/newroot/usr/sbin/lt86102d", NULL, MS_BIND, NULL))
        fail("HDMI controller bind mount");
    """ + hook)
marker = '\texecl("/sbin/init",'
assert s.count(marker)==1
s = s.replace(marker, r'''
    /* Reboot even if networking or the display fails. The child is a
       separate process with no open disk file. A normal reboot kills it. */
    pid_t guard = fork();
    if (guard < 0) fail("fork rollback");
    if (!guard) {
        unsigned left = ROLLBACK_SECONDS;
        while (left) left = sleep(left);
        sync();
        reboot(RB_AUTOBOOT);
        _exit(1);
    }
''' + marker)
assert sys.argv[2] in ("1200", "8400") and s.count("ROLLBACK_SECONDS") == 1
Path("trial-init.c").write_text(s.replace("ROLLBACK_SECONDS", sys.argv[2]))
PY
gcc -Os -static -s -o initramfs/init trial-init.c
lab_flags=(-DRM10_GPIO_CDEV)
if [[ ${RM10_LAB_MAC:-0} == 1 ]]; then
    lab_flags+=(-DRM10_LAB_MAC)
fi
gcc -Os -static -s "${lab_flags[@]}" -o initramfs/lt86102d "$base/src/lt86102d/lt86102d.c"
! strings initramfs/init | grep -F /dev/mmcblk0p3 || exit 1
strings initramfs/init |grep -F /userdata/system/os/a.squashfs
python3 -I "$b/mkboot.py" cpio initramfs initramfs.cpio
python3 -I "$b/mkboot.py" resource "$dtb" resource.img "$b/uboot-screens"
cp "$b/boot.its" .
mkimage -E -p 0x800 -f boot.its trial.img > fit.txt
test "$(stat -c %s trial.img)" -lt 33554432
for part in "0 $dtb" '1 Image' '2 initramfs.cpio' '3 resource.img'; do
    read -r index path <<<"$part"
    dumpimage -T flat_dt -p "$index" -o "component-$index" trial.img >/dev/null
    cmp "$path" "component-$index"
    grep -q "$(sha256sum "$path"|cut -d' ' -f1)" fit.txt
done
sha256sum trial.img Image "$dtb" initramfs.cpio resource.img > SHA256SUMS
cat SHA256SUMS
