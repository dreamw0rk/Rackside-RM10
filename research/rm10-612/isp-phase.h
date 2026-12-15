// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <stdint.h>

// Profile 23 only, qualified for 2304x1440p at 59.90-60.00 Hz.
// Age is measured from the last *accepted* ISP SOF, never from an
// estimated clock that accumulates drift. Return a delay in us, or -1
// to use the existing single-job disconnected mode (70).
static inline int isp_rearm_delay(uint64_t age_us) {
    if(age_us<21500) return 0;
    if(age_us>250000) return -1;
    // Submit well beyond line 512 but before blanking. This makes the
    // driver's mode 69 detach, clear the DVBM FIFO and wait for a new ID.
    // Only the driver can accept the real source and slot at launch.
    const int period=16683, first=8500, last=13000;
    int phase=(int)(age_us%period);
    if(phase<first) return first-phase;
    if(phase>last) return period-phase+first;
    return 0;
}

static inline int isp_prefix_allowed(uint32_t previous,uint32_t current) {
    return previous && current>previous && current-previous==1;
}
