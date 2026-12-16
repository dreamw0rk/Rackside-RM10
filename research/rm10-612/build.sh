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
    if [[ ${RM10_LAB_LT6911_GUARDS:-0} == 1 ]]; then
        bridge=drivers/media/i2c/lt6911c.c
        echo "c9f416f7fc68891ce33d235a77669a330a19841ca1a8a205337edd17bda0fe73  $bridge" | sha256sum -c -
        git apply --unidiff-zero --whitespace=error --no-index "$lab/rackside-lt6911c.patch"
        echo "99d1be4490321c2602ed7bf07f5254e9c62aeb54242131d70f51f3444499c4a5  $bridge" | sha256sum -c -
    fi
    if [[ ${RM10_LAB_SLICE_IRQ:-0} == 1 ]]; then
        driver=drivers/video/rockchip/mpp/mpp_rkvenc2.c
        echo "40cad7700a1163bf9ce74da3110d18621b73305c2df4505f32b8088a87b8f6ee  $driver" | sha256sum -c -
        git apply --unidiff-zero --whitespace=error --no-index "$lab/vepu511.patch"
        echo "fbd32d9d204f2030d32ba5f6e81c54fd0b33dc2a9c8d216cba6f21ecaa5ed058  $driver" | sha256sum -c -
    fi
    if [[ ${RM10_LAB_CSI_LINE:-0} == 1 ]]; then
        cif=drivers/media/platform/rockchip/cif
        before=$(cat "$cif"/{mipi-csi2.c,mipi-csi2.h,capture.c,dev.c} | sha256sum)
        test "${before%% *}" = aa064f473d213685b4c76be1d25fde785c9d9b819e4eea96d46b0baea20b08f8
        git apply --unidiff-zero --whitespace=error --no-index "$lab/csi-line.patch"
        after=$(cat "$cif"/{mipi-csi2.c,mipi-csi2.h,capture.c,dev.c} | sha256sum)
        test "${after%% *}" = 08c7ce96e71402238aa382283cefc26fd2e19aea83d6755cc3b75354b7d08d90
    fi
    if [[ ${RM10_LAB_DVBM:-0} == 1 ]]; then
        # The lab probe and gate are specific to this 2304x1440 boot.
        test "${RM10_LAB_CSI_LINE:-0}" = 1
        test "${RM10_LAB_SLICE_IRQ:-0}" = 1
        test "${RM10_LAB_MAC:-0}" = 1
        test "${RM10_LAB_LT6911_GUARDS:-0}" = 1
        dvbm=drivers/video/rockchip/dvbm/rockchip_dvbm.c
        echo "d8c901b06a10f2597e5180e05f9b327ab3e0f8743bbe585c268ab571ba77884a  $dvbm" | sha256sum -c -
        git apply --unidiff-zero --whitespace=error --no-index "$lab/dvbm.patch"
        cmp "$lab/rm10-gate.h" include/soc/rockchip/rm10-gate.h
    fi
    if [[ ${RM10_LAB_ONLINE:-0} == 1 ]]; then
        test "${RM10_LAB_DVBM:-0}" = 1
        online=(include/soc/rockchip/rm10-gate.h
                drivers/video/rockchip/dvbm/rm10-gate.inc
                drivers/media/platform/rockchip/cif/capture.c
                drivers/video/rockchip/mpp/mpp_rkvenc2.c)
        before=$(cat "${online[@]}" | sha256sum)
        test "${before%% *}" = 3e5ea6d0d63563ba8c662308068662d68994ad8acec904f8b1f2f5c10628a3b4
        git apply --unidiff-zero --whitespace=error --no-index "$lab/online.patch"
        after=$(cat "${online[@]}" | sha256sum)
        test "${after%% *}" = d016d81abc48f727a2e4a5ace0fee0dcf82fa3ea98ff19a1c05384fe72b4ec0d
        cmp "$lab/rm10-online.h" include/soc/rockchip/rm10-gate.h
    fi
    if [[ ${RM10_LAB_ISP:-0} == 1 ]]; then
        test "${RM10_LAB_ONLINE:-0}" = 1
        isp=(arch/arm64/boot/dts/rockchip/rv1126bp-gl-rm10.dts
             drivers/media/platform/rockchip/isp/common.c
             drivers/media/platform/rockchip/isp/dev.c
             drivers/media/platform/rockchip/isp/isp_dvbm.c
             drivers/media/platform/rockchip/isp/capture_v35.c
             drivers/video/rockchip/dvbm/rockchip_dvbm.c
             drivers/video/rockchip/dvbm/rm10-gate.inc
             drivers/media/platform/rockchip/cif/capture.c
             drivers/media/platform/rockchip/cif/subdev-itf.c
             drivers/media/platform/rockchip/cif/subdev-itf.h
             drivers/media/platform/rockchip/isp/rkisp.c
             drivers/media/platform/rockchip/isp/capture.c)
        before=$(cat "${isp[@]}" | sha256sum)
        test "${before%% *}" = cbcccacdf237dd2376d88f5bcd571d2ad3653d7edcb929efbed745d1a861d1ce
        git apply --unidiff-zero --whitespace=error --no-index "$lab/isp.patch"
        after=$(cat "${isp[@]}" | sha256sum)
        test "${after%% *}" = a9396fee37feb9654b73dec7c1f16226505aed1dfa361ae28678c17cbc2f0aa4
    fi
    if [[ ${RM10_LAB_IDS:-0} == 1 ]]; then
        test "${RM10_LAB_ISP:-0}" = 1
        ids=(include/soc/rockchip/rm10-gate.h
             drivers/video/rockchip/dvbm/rm10-gate.inc
             drivers/video/rockchip/mpp/mpp_rkvenc2.c
             drivers/media/platform/rockchip/isp/isp_dvbm.c)
        before=$(cat "${ids[@]}" | sha256sum)
        test "${before%% *}" = 6188df465249d1bcd3cf3a41fd5fafd51898e02e71ac16dc61cfcbfcfbd682e9
        git apply --unidiff-zero --whitespace=error --no-index "$lab/ids.patch"
        after=$(cat "${ids[@]}" | sha256sum)
        test "${after%% *}" = 255e9a0d2afcce21abcb86d4a08e7ef05652e407461d38615b127891f4ad687c
    fi
    if [[ ${RM10_LAB_ISP_RETAIN:-0} == 1 ]]; then
        test "${RM10_LAB_IDS:-0}" = 1
        git apply --unidiff-zero --whitespace=error --no-index "$lab/isp-retain.patch"
        echo "593bf86bf5fbd7f665b1c956ec61789c0126cb0f2f8d706524bf2809090e7073  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
    fi
    if [[ ${RM10_LAB_ISP_ADMISSION:-0} == 1 ]]; then
        test "${RM10_LAB_ISP_RETAIN:-0}" = 1
        git apply --unidiff-zero --whitespace=error --no-index "$lab/isp-admission.patch"
        cp "$lab/isp-admission.h" drivers/video/rockchip/dvbm/
        echo "f7515b9be1ed0b7e6251e3f9b0cbc012a47f1991e7921a87225f6d0c8b21ef93  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
    fi
    export ARCH=arm64 LOCALVERSION=-rm10-slice1
    make rv1126bp_gl_rm10_defconfig
    printf 'CONFIG_IKCONFIG=y\nCONFIG_IKCONFIG_PROC=y\n' > ../extra.config
    if [[ ${RM10_LAB_DVBM:-0} == 1 ]]; then
        echo CONFIG_ROCKCHIP_DVBM=y >> ../extra.config
    fi
    scripts/kconfig/merge_config.sh -m .config ../overlay/patches/kernel/rm10.config ../extra.config
    make olddefconfig
    if [[ ${RM10_LAB_DVBM:-0} == 1 ]]; then
        grep -qx CONFIG_ROCKCHIP_DVBM=y .config
    fi
    make -j"${JOBS:-8}" Image rockchip/rv1126bp-gl-rm10.dtb
)
"$lab/make-fit.sh" linux fit
