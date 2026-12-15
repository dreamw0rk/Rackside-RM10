#!/bin/bash
# Prepare only a private ARM64 staging tree. No writes to the RM10.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
kernel=$(realpath "${1:?built 6.12 tree}")
archive=$(realpath "${2:?AIC8800 source archive}")
stage=$(realpath "${3:?empty staging directory}")
cd "$stage"
test "$(uname -m)" = aarch64
export ARCH=arm64 LOCALVERSION=-rm10-slice1
release=$(cat "$kernel/include/config/kernel.release")
test "$release" = 6.12.69-rm10-slice1
echo "a5d1dc573c07b23fa50fba653ae51da11e2d74e2ecfdd6d0a1cf6afa9a06be74  $archive" | sha256sum -c -
mkdir aic modules
tar xzf "$archive" -C aic --strip-components=1
for patch in "$repo"/patches/aic8800/*.patch;do
    patch --batch --fuzz=0 -d aic -p1 <"$patch"
done
if [[ -e "$here/aic612.patch" ]]; then
    patch --batch --fuzz=0 -d aic -p1 <"$here/aic612.patch"
fi
driver="$stage/aic/src/SDIO/driver_fw/driver/aic8800"
opts=(CONFIG_PLATFORM_ROCKCHIP2=y CONFIG_PLATFORM_UBUNTU=n
      CONFIG_AIC_WLAN_SUPPORT=m CONFIG_AIC8800_WLAN_SUPPORT=m CONFIG_AIC8800_BTLPM_SUPPORT=m
      CONFIG_AIC_FW_PATH='"/lib/firmware/aic8800D80"')
make -C "$kernel" -j"${JOBS:-8}" modules
make -C "$kernel" M="$driver" -j"${JOBS:-8}" "${opts[@]}" modules
for file in "$kernel"/drivers/net/wireless/rockchip_wlan/rkwifi/bcmdhd/bcmdhd.ko "$driver"/*/*.ko;do
    case "$file" in
        "$kernel"/*) dest=kernel/${file#"$kernel"/} ;;
        "$driver"/*) dest=extra/${file#"$driver"/} ;;
    esac
    test "$(modinfo -F vermagic "$file" | cut -d' ' -f1)" = "$release"
    install -Dm644 "$file" "modules/$dest"
    strip --strip-debug "modules/$dest"
done
for name in aic8800_bsp aic8800_fdrv aic8800_btlpm; do
    test -s "modules/extra/$name/$name.ko"
done
cp "$kernel"/modules.{builtin,builtin.modinfo,order} modules/
mkdir -p system/usr/lib/modules
mv modules "system/usr/lib/modules/$release"
ln -s usr/lib system/lib
depmod -b "$stage/system" -F "$kernel/System.map" -e "$release" 2>depmod.log
cat depmod.log
test ! -s depmod.log
