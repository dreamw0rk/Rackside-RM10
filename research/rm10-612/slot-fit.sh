#!/bin/bash
# Generate a Rackside A/B boot FIT, distinct from the recovery test FIT.
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
board="$repo/os/board/rm10"
kernel=$(realpath "${1:?built kernel}")
out=$(realpath "${2:?empty staging directory}")
cd "$out"
test "$(uname -m)" = aarch64
test "$(cat "$kernel/include/config/kernel.release")" = 6.12.69-rm10-slice1
for option in ROCKCHIP_DVBM VIDEO_ROCKCHIP_ISP ROCKCHIP_MPP_RKVENC2 VIDEO_LT6911C VIDEO_ROCKCHIP_CIF DWMAC_ROCKCHIP USB_CONFIGFS_F_HID SQUASHFS_XZ BLK_DEV_LOOP OVERLAY_FS BLK_DEV_INITRD;do
    grep -qx "CONFIG_${option}=y" "$kernel/.config" || { echo "missing $option";exit 1; }
done
grep -qx CONFIG_PANIC_TIMEOUT=10 "$kernel/.config"
mkdir initramfs-slots
gcc -Wall -Wextra -Werror -Os -static -s -DSLOTS -o initramfs-slots/init "$repo/os/package/initramfs-init/src/init.c"
strings initramfs-slots/init |grep -F /dev/mmcblk0p3
strings initramfs-slots/init |grep -F /userdata/system/os
gcc -Os -static -s -DRM10_GPIO_CDEV -DRM10_MOONLIGHT -o lt86102d "$repo/src/lt86102d/lt86102d.c"
cp --sparse=never "$kernel/arch/arm64/boot/Image" .
# These are the bytes exported by /sys/kernel/notes on this exact build.
objcopy --dump-section .notes=kernel.notes "$kernel/vmlinux" /dev/null
test -s kernel.notes
dtb=rv1126bp-gl-rm10.dtb
cp "$kernel/arch/arm64/boot/dts/rockchip/$dtb" .
args=$(fdtget "$dtb" /chosen bootargs)
[[ "$args" != *rm10.trial* && "$args" != *systemd.mask* ]]
fdtput -t s "$dtb" /chosen bootargs "$args panic=10"
python3 -I "$board/mkboot.py" cpio initramfs-slots initramfs-slots.cpio
python3 -I "$board/mkboot.py" resource "$dtb" resource.img "$board/uboot-screens"
sed -e 's/"initramfs.cpio"/"initramfs-slots.cpio"/' -e 's/RM10 development boot/RM10 boot/' "$board/boot.its" >boot.its
mkimage -E -p 0x800 -f boot.its boot.img >fit.txt
test "$(stat -c %s boot.img)" -lt 33554432
parts=("$dtb" Image initramfs-slots.cpio resource.img)
for i in 0 1 2 3;do
    dumpimage -T flat_dt -p "$i" -o "check-$i" boot.img >/dev/null
    cmp "check-$i" "${parts[i]}"
    grep -q "$(sha256sum "check-$i" | cut -d' ' -f1)" fit.txt
done
sha256sum boot.img "${parts[@]}" lt86102d >SHA256SUMS
sha256sum -c SHA256SUMS
