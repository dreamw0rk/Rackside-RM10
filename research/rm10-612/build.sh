#!/bin/bash
# Run inside a disposable ARM64 Linux build directory.
# No installation step. Does not connect to hardware.
set -euo pipefail
lab=$(cd "$(dirname "$0")" && pwd)
id=470f9dccbdc42e7b8a824d0a5c5640a10e9457d2
tarball=$(realpath "${1:?path to the Rockchip kernel archive}")
echo "3b6da867142d24b7d0282763debc072992f5d3bccc8c3dd7c9e68186b0284990  $tarball" | sha256sum -c -
test "$(uname -m)" = aarch64
mkdir linux overlay fit
cp -R "$lab/../../patches" overlay/
patch --batch --fuzz=0 -d overlay -p1 < "$lab/context.patch"
tar xzf "$tarball" -C linux --strip-components=1 "kernel-$id"
(
    cd linux
    for p in ../overlay/patches/kernel/[0-9]*.patch "$lab/drivers.patch" "$lab/cif.patch"; do
        git apply --whitespace=nowarn --no-index "$p"
    done
    export ARCH=arm64 LOCALVERSION=-rm10-slice1
    make rv1126bp_gl_rm10_defconfig
    printf 'CONFIG_IKCONFIG=y\nCONFIG_IKCONFIG_PROC=y\n' > ../extra.config
    scripts/kconfig/merge_config.sh -m .config ../overlay/patches/kernel/rm10.config ../extra.config
    make olddefconfig
    make -j"${JOBS:-8}" Image rockchip/rv1126bp-gl-rm10.dtb
)
"$lab/make-fit.sh" linux fit
