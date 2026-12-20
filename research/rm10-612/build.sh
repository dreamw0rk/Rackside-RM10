#!/bin/bash
# Run inside a disposable ARM64 Linux build directory.
# No installation step. Does not connect to hardware.
set -euo pipefail
lab=$(cd "$(dirname "$0")" && pwd)
id=470f9dccbdc42e7b8a824d0a5c5640a10e9457d2
tarball=$(realpath "${1:?path to the Rockchip kernel archive}")
echo "3b6da867142d24b7d0282763debc072992f5d3bccc8c3dd7c9e68186b0284990  $tarball" | sha256sum -c -
test "$(uname -m)" = aarch64
case "${RM10_LAB_ISP_WINDOW:-}" in
    ""|0|1) ;;
    *) echo "Expected RM10_LAB_ISP_WINDOW=0 or 1" >&2; exit 1 ;;
esac
case "${RM10_LAB_ISP_SOF_WAIT:-}" in
    ""|0|1) ;;
    *) echo "Expected RM10_LAB_ISP_SOF_WAIT=0 or 1" >&2; exit 1 ;;
esac
case "${RM10_LAB_MPP_RT:-}" in
    ""|0|1) ;;
    *) echo "Expected RM10_LAB_MPP_RT=0 or 1" >&2; exit 1 ;;
esac
mkdir linux overlay fit
cp -R "$lab/../../patches" overlay/
patch --batch --fuzz=0 -d overlay -p1 < "$lab/context.patch"
tar xzf "$tarball" -C linux --strip-components=1 "kernel-$id"
(
    cd linux
    for p in ../overlay/patches/kernel/[0-9]*.patch "$lab/drivers.patch" "$lab/cif.patch"; do
        git apply --whitespace=nowarn --no-index "$p"
    done
    echo "b2a6537a588ef8e6db9260f1c0c56498fb8c48912f1bd039885c724fa7cbedb6  drivers/gpu/drm/rockchip/dw-mipi-dsi-rockchip.c" | sha256sum -c -
    echo "f8b86c0bbe69a6787eda7bba781f3b106fdef7655bfe7e96dc351a50fc3a4180  drivers/gpu/drm/rockchip/rockchip_drm_vop.c" | sha256sum -c -
    echo "1f585dcfaedeacd90521a080c4045317f5474cb3057c3467260f0f233cbc96cd  drivers/input/touchscreen/spd2010.c" | sha256sum -c -
    git apply --whitespace=error --no-index "$lab/display-fixes.patch"
    echo "8ffbc7f990fd2ac638bb5cce433afc762b1ae2048745fc68e41f514b55680b3c  drivers/gpu/drm/rockchip/dw-mipi-dsi-rockchip.c" | sha256sum -c -
    echo "c3c5a18376e5bec3175fb061aa4860e56122215064be1432197ca9990e396165  drivers/gpu/drm/rockchip/rockchip_drm_vop.c" | sha256sum -c -
    echo "2d8b9025ceb7bf019a82867d60b3332ccc7d14c53ce00254e5d0e3dec8ef5b75  drivers/input/touchscreen/spd2010.c" | sha256sum -c -
    dsi_phy=drivers/phy/rockchip/phy-rockchip-inno-dsidphy.c
    echo "8c93a9c7fd6033f030f5e7b3cf8feef5d9727384f3a754863366d55972d09bc9  $dsi_phy" | sha256sum -c -
    git apply --whitespace=error --no-index "$lab/rm10-dsi-phy.patch"
    echo "1963f1b2e8c2e2abb8de91040e950ba47411912510888b86cb4c76558276b66a  $dsi_phy" | sha256sum -c -
    bash "$lab/test-dsi-phy.sh" "$PWD"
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
    if [[ ${RM10_LAB_MODES:-0} == 1 ]]; then
        test "${RM10_LAB_IDS:-0}" = 1
        # Multi-mode releases must also qualify the first FIFO slot. An
        # explicit pair of zeros is reserved for reproducing the RC2.8 kernel.
        : "${RM10_LAB_ISP_RETAIN:=1}" "${RM10_LAB_ISP_ADMISSION:=1}"
        case "$RM10_LAB_ISP_RETAIN:$RM10_LAB_ISP_ADMISSION" in
            1:1|0:0) ;;
            *) echo "Multi-mode requires both FIFO guards or neither" >&2; exit 1 ;;
        esac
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
        echo "ee05749e1ad97224b66a2a39257f0c7fc3fb05a06e566d0a821fecaa4e82df7f  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
    fi
    if [[ ${RM10_LAB_MODES:-0} == 1 ]]; then
        git apply --unidiff-zero --whitespace=error --no-index "$lab/isp-modes.patch"
        if [[ $RM10_LAB_ISP_ADMISSION == 1 ]]; then
            gate=d17b5b76ba041063d6f4e0188c4ecfe5dbe95544b0e0bea53a99d86bb4af8033
        else
            gate=7edf9d941c9625930ab02dbd0123fc866143836d42ed3f05241ad40701f1f6cf
        fi
        echo "$gate  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
    fi
    if [[ ${RM10_LAB_MODES:-0} == 1 && ${RM10_LAB_ISP_ADMISSION:-0} == 1 ]]; then
        : "${RM10_LAB_ISP_WINDOW:=1}" "${RM10_LAB_ISP_SOF_WAIT:=1}" "${RM10_LAB_MPP_RT:=1}"
        if [[ $RM10_LAB_ISP_SOF_WAIT == 1 && $RM10_LAB_ISP_WINDOW != 1 ]]; then
            echo "ISP SOF wait requires RM10_LAB_ISP_WINDOW=1" >&2
            exit 1
        fi
        echo "da9729d7c714ec4d16ca82b1ab4c406a16d0ab26f4351f4495db04f1bbfd8e21  drivers/video/rockchip/mpp/mpp_rkvenc2.c" | sha256sum -c -
        git apply --unidiff-zero --whitespace=error --no-index "$lab/isp-timeout.patch"
        echo "81de6e8e1eeb9c10ba5c34e96f83f2443c380ecc3144544ed274b537490a19c4  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
        echo "01db66077591f0a4f2531bf50c60ef34ffa6e15da0653e6abeb11749a0edcf55  drivers/video/rockchip/mpp/mpp_rkvenc2.c" | sha256sum -c -
        echo "06bd195a23f98ab56b4890cf112b2443d469ed691beeb039317795e0b4e1f32d  include/soc/rockchip/rm10-gate.h" | sha256sum -c -
        git apply --whitespace=error --no-index "$lab/isp-fixes.patch"
        echo "bbb0996b5e13c57b0c0fe64a7d9410916dd4f9ea918d5a2aa77360a725a71ffa  include/soc/rockchip/rm10-gate.h" | sha256sum -c -
        echo "0730c0a5eaa7fc0c83408ee7711643730126c8883352fe116120910dc00fc539  drivers/video/rockchip/mpp/mpp_rkvenc2.c" | sha256sum -c -
        echo "df7cbb3caba5a09143f4f1fceaf227b039710de0e8051e365057b86e1c2a4461  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
        bash "$lab/test-isp-gate.sh" "$PWD" --rc2101
        if [[ $RM10_LAB_ISP_WINDOW == 1 ]]; then
            git apply --unidiff-zero --whitespace=error --no-index "$lab/isp-window.patch"
            echo "f137110d421a5ea5310dcdc5e8405fbb4c10f522ed270e2965ec7e9ee97071ff  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
            if [[ $RM10_LAB_ISP_SOF_WAIT == 1 ]]; then
                git apply --unidiff-zero --whitespace=error --no-index "$lab/isp-sof-wait.patch"
                echo "865b32fc02567d4e4bcb866637e3d0a6cdeeeaa48dc70604368cbc9a1784a484  drivers/video/rockchip/dvbm/rm10-gate.inc" | sha256sum -c -
            fi
            bash "$lab/test-isp-gate.sh" "$PWD"
        fi
        if [[ $RM10_LAB_MPP_RT == 1 ]]; then
            mpp_srv=drivers/video/rockchip/mpp/mpp_service.c
            echo "f568a6a1c42f46002d5269986678bd072fca500f5843ac9c78f95fd1dc653d31  $mpp_srv" | sha256sum -c -
            git apply --unidiff-zero --whitespace=error --no-index "$lab/mpp-rt-worker.patch"
            echo "bcbb6d6e2f52c192964fcbfabfdac858570137ebe61867485e1fb42be27d5503  $mpp_srv" | sha256sum -c -
        fi
    else
        test "${RM10_LAB_ISP_WINDOW:-0}" = 0 && test "${RM10_LAB_ISP_SOF_WAIT:-0}" = 0 ||
            { echo "ISP window/SOF wait require modes and admission" >&2; exit 1; }
    fi
    export ARCH=arm64 LOCALVERSION=-rm10-slice1
    make rv1126bp_gl_rm10_defconfig
    printf 'CONFIG_IKCONFIG=y\nCONFIG_IKCONFIG_PROC=y\n' > ../extra.config
    if [[ ${RM10_LAB_DVBM:-0} == 1 ]]; then
        echo CONFIG_ROCKCHIP_DVBM=y >> ../extra.config
    fi
    if [[ ${RM10_LAB_FTRACE:-0} == 1 ]]; then
        printf 'CONFIG_FTRACE=y\nCONFIG_SCHED_DEBUG=y\n' >> ../extra.config
    fi
    scripts/kconfig/merge_config.sh -m .config ../overlay/patches/kernel/rm10.config ../extra.config
    make olddefconfig
    ! grep -qx CONFIG_FRAMEBUFFER_CONSOLE=y .config
    grep -qx CONFIG_PREEMPT=y .config
    ! grep -qx CONFIG_PREEMPT_NONE=y .config
    grep -qx CONFIG_HZ_1000=y .config
    grep -qx CONFIG_HZ=1000 .config
    grep -qx CONFIG_CC_OPTIMIZE_FOR_PERFORMANCE=y .config
    grep -qx CONFIG_CPU_FREQ_GOV_SCHEDUTIL=y .config
    ! grep -qx CONFIG_RT_GROUP_SCHED=y .config
    grep -qx CONFIG_NET_SCH_FQ=y .config
    grep -qx CONFIG_NET_SCH_ETF=y .config
    if [[ ${RM10_LAB_DVBM:-0} == 1 ]]; then
        grep -qx CONFIG_ROCKCHIP_DVBM=y .config
    fi
    make -j"${JOBS:-8}" Image rockchip/rv1126bp-gl-rm10.dtb
)
"$lab/make-fit.sh" linux fit
