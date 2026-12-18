// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <stdint.h>
#include "isp-size.h"

// Profile 23. The ultrawide EDID uses a 50 Hz frame period.
// Age is measured from the last *accepted* ISP SOF, never from an
// estimated clock that accumulates drift. A late job must disconnect even
// if the phase heuristic recommends zero additional sleep.
static inline int isp_must_disconnect(uint64_t age_us) {
    return age_us>=21500;
}

static inline int isp_rearm_delay(uint64_t age_us) {
    if(age_us<21500) return 0;
    if(age_us>250000) return -1;
    // Aim beyond line 512 and before blanking. Mode 70 forces a reset
    // independently of the estimated phase. Negative means skip the sleep.
    const int period=RM10_WIDTH==3440?20000:16683, first=8500, last=13000;
    int phase=(int)(age_us%period);
    if(phase<first) return first-phase;
    if(phase>last) return period-phase+first;
    return 0;
}

static inline int isp_prefix_allowed(uint32_t previous,uint32_t current) {
    return previous && current>previous && current-previous==1;
}
