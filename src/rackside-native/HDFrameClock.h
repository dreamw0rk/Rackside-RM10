// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

// Render queue only. Times are monotonic microseconds. Return zero when
// the frame is due already. Never sleep the receiver or retain a frame.
typedef struct {
    uint64_t phase, arrival;
    uint32_t number;
} RNHDFrameClock;

static inline unsigned rnHDLead(RNHDFrameClock *c, uint32_t number,
                                uint64_t arrival, uint64_t now, unsigned bias) {
    if (!arrival || now<arrival || bias>10500) {
        *c=(RNHDFrameClock){0};
        return 0;
    }
    uint32_t step=number-c->number;
    uint64_t phase=arrival;
    if (c->arrival && step==1 && arrival>c->arrival && arrival-c->arrival<=66668) {
        uint64_t expected=c->phase+16667;
        // Follow source clock drift. Don't shift the next deadline by
        // the entire network delay of a late frame or a compressed pair.
        if (arrival>=expected && arrival-expected<=40000)
            phase=expected+(arrival-expected>2000?125:(arrival-expected)/16);
        else if (arrival<expected && expected-arrival<=25000)
            phase=expected-(expected-arrival>2000?125:(expected-arrival)/16);
    }
    *c=(RNHDFrameClock){.phase=phase,.arrival=arrival,.number=number};
    uint64_t target=phase+bias;
    if (target>arrival+bias+2000) target=arrival+bias+2000;
    return target>now+250 ? (unsigned)(target-now) : 0;
}
