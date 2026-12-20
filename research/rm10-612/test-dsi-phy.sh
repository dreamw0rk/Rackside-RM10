#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# Replay the patched BSP driver against a memory-backed PHY on the build host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
driver="${1:?patched Linux tree}/drivers/phy/rockchip/phy-rockchip-inno-dsidphy.c"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^#define UPDATE(/,/^#define REG_POSTDIV(/p
        /^enum phy_max_rate {/,/^};/p
        /^struct inno_video_phy_reg {/,/^};/p
        /^static const struct inno_video_phy_reg inno_video_phy_reg_8bits =/,/^};/p' \
    "$driver" >"$tmp/phy-regs.inc"
{
    sed -n '/^static void phy_update_bits(/,/^}/p' "$driver"
    for pll in 1ghz_or_1_5ghz 2_5ghz_or_4_5ghz; do
        echo 'static unsigned long'
        sed -n "/^inno_dsidphy_max_${pll}_pll_calc_rate(/,/^}/p" "$driver"
    done
    sed -n '/^static void inno_mipi_dphy_max_2_5ghz_pll_enable(/,/^}/p
            /^static int inno_dsidphy_configure(/,/^}/p' "$driver"
} >"$tmp/phy-code.inc"
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -I"$tmp" "$here/test-dsi-phy.c" -o "$tmp/replay"
"$tmp/replay"
