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
    if [[ ${2:-} == --rc2101 ]] || ! grep -q 'READ_ONCE(producer.seq)' "$gate/rm10-gate.inc"; then
        mode=-DREPLAY_RC2101
    fi
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^#define V511_/p; /^bool rm10_arm_ids(/,/^}/p' "$gate/rm10-gate.inc" >"$tmp/gate.inc"
extra_flags=(-DREPLAY_NO_SOF_WAIT)
if [[ $mode == -DREPLAY_CURRENT ]] && grep -q 'wait_event_hrtimeout' "$gate/rm10-gate.inc"; then
    sed -n '/^void rm10_stop(/,/^}/p' "$gate/rm10-gate.inc" >"$tmp/stop.inc"
    test -s "$tmp/stop.inc"
    extra_flags=(-DREPLAY_SOF_WAIT)
fi
if [[ $mode != -DREPLAY_RC28 ]]; then
    sed -n '/^static bool rm10_next_slice(/,/^}/p' "$gate/../mpp/mpp_rkvenc2.c" >"$tmp/next-slice.inc"
    test -s "$tmp/next-slice.inc"
fi
"${CC:-cc}" "$mode" "${extra_flags[@]}" -std=gnu11 -Wall -Wextra -Werror -I"$tmp" -I"$gate" "$here/test-isp-gate.c" -o "$tmp/replay"
"$tmp/replay"
if [[ $(uname -s) == Linux && $mode != -DREPLAY_RC28 ]]; then
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror "$here/test-isp-refusal.c" -o "$tmp/refusal"
    "$tmp/refusal"
fi
