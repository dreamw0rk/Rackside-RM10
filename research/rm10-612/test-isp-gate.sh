#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
# Run on a host with a C compiler. Pass the patched kernel tree to replay
# register observations through the actual rm10_arm_ids implementation.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
gate="${1:?patched Linux tree}/drivers/video/rockchip/dvbm"
mode=-DREPLAY_CURRENT
if [[ ${2:-} == --rc28 ]]; then
    mode=-DREPLAY_RC28
    ! grep -q rm10_isp_admit "$gate/rm10-gate.inc" || exit 1
else
    cmp "$here/isp-admission.h" "$gate/isp-admission.h"
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^#define V511_/p; /^bool rm10_arm_ids(/,/^}/p' "$gate/rm10-gate.inc" >"$tmp/gate.inc"
if [[ $mode == -DREPLAY_CURRENT ]]; then
    sed -n '/^static bool rm10_next_slice(/,/^}/p' "$gate/../mpp/mpp_rkvenc2.c" >"$tmp/next-slice.inc"
    test -s "$tmp/next-slice.inc"
fi
"${CC:-cc}" "$mode" -std=gnu11 -Wall -Wextra -Werror -I"$tmp" -I"$gate" "$here/test-isp-gate.c" -o "$tmp/replay"
"$tmp/replay"
