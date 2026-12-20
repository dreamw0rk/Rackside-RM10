// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <stdint.h>
#include "isp-size.h"

// Profile 23. The ultrawide EDID uses a 40 Hz (25 ms) frame period.
// Age is measured from the last *accepted* ISP SOF, never from an
// estimated clock that accumulates drift. A late job must disconnect even
// if the phase heuristic recommends zero additional sleep.
#define RM10_PERIOD_US (RM10_WIDTH==3440?25000:16683)
#define RM10_LATE_US (RM10_WIDTH==3440?29500u:21500u)
static inline int isp_must_disconnect(uint64_t age_us) {
    return age_us>=RM10_LATE_US;
}

static inline int isp_rearm_delay(uint64_t age_us) {
    if(age_us<RM10_LATE_US) return 0;
    if(age_us>250000) return -1;
    // Aim beyond line 512 and before blanking. Mode 70 forces a reset
    // independently of the estimated phase. Negative means skip the sleep.
    const int period=RM10_PERIOD_US;
    const int first=RM10_WIDTH==3440?12500:8500;
    const int last=RM10_WIDTH==3440?19500:13000;
    int phase=(int)(age_us%period);
    if(phase<first) return first-phase;
    if(phase>last) return period-phase+first;
    return 0;
}

static inline int isp_prefix_allowed(uint32_t previous,uint32_t current) {
    return previous && current>previous && current-previous==1;
}
