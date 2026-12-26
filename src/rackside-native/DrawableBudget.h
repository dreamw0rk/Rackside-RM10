// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

// Called on the serial render queue. A limit of 3 is a short recovery
// window, not a queue of three decoded frames. The normal maximum is 2.
typedef struct {
    uint64_t previous;
    unsigned target, stalls, age, quiet, behind, cooldown;
    unsigned pressure;
    bool fast;
} RNDrawableBudget;

// At 120 Hz regular frames are 8333 us apart. Under backpressure the
// latest-frame renderer can skip an arrival while waiting for a surface.
// Include those intervals, but don't react to a burst or a single spike.
static inline unsigned rnFastDrawableLimit(RNDrawableBudget *b,unsigned depth,
        uint64_t arrival,uint64_t wait,uint64_t lastShown) {
    uint64_t delta=arrival-b->previous;
    b->previous=arrival;
    if (b->target && depth!=b->target) return 0;
    if (delta>70000 || delta<3800) {
        b->pressure=0;
        if (depth==3 && delta>70000) {
            b->cooldown=12;
            return b->target=2;
        }
    }
    if (depth==3) {
        // The third slot must not turn into an extra queue of old pictures.
        bool lag=lastShown && arrival>lastShown && arrival-lastShown>58000;
        b->behind=lag ? b->behind+1 : 0;
        b->quiet=wait<2000 ? b->quiet+1 : 0;
        ++b->age;
        if (b->age<90 && b->quiet<12 && b->behind<6) return 0;
        b->pressure=0;
        b->cooldown=b->behind>=6 ? 18 : 5;
        return b->target=2;
    }
    if (b->cooldown) { --b->cooldown; return 0; }
    if (delta<3800 || delta>70000) return 0;
    if (wait>=12500 && delta>=12000) b->pressure+=3;
    else if (wait>=8000) b->pressure+=2;
    else if (wait>=6500) ++b->pressure;
    else if (b->pressure) --b->pressure;
    if (b->pressure<6) return 0;
    b->age=b->quiet=b->behind=b->pressure=0;
    return b->target=3;
}

static inline unsigned rnDrawableLimit(RNDrawableBudget *b, unsigned depth,
                                       uint64_t arrival, uint64_t wait, bool pending) {
    // A close pair is not sustained pressure. Let the layer pace such pairs
    // rather than allowing the new frame to displace the first before display.
    bool regular=arrival>b->previous && b->previous && arrival-b->previous>=9000 &&
                 arrival-b->previous<=25000;
    b->previous=arrival;
    if (b->target && depth!=b->target) return 0; // AppKit update still pending
    if (depth==3) {
        b->age++;
        b->behind=pending ? b->behind+1 : 0;
        b->quiet=!pending && wait<1000 ? b->quiet+1 : 0;
        if (regular && b->age<12 && b->behind<4 && b->quiet<4) return 0;
        b->cooldown=b->behind>=4 ? 60 : 12;
        b->stalls=0;
        return b->target=2;
    }
    if (b->cooldown) { b->cooldown--; return 0; }
    b->stalls=regular && wait>=2000 ? b->stalls+1 : 0;
    if (b->stalls<2) return 0;
    b->age=b->quiet=b->behind=0;
    return b->target=3;
}

static inline unsigned rnSelectDrawableLimit(RNDrawableBudget *b,unsigned depth,
        uint64_t arrival,uint64_t wait,uint64_t shown,bool pending,bool fast) {
    if (b->fast!=fast) {
        // Wait for an in-flight AppKit change before returning to two.
        if (b->target && b->target!=depth) return 0;
        *b=(RNDrawableBudget){.fast=fast,.target=2};
        if (depth!=2) return 2;
    }
    return fast ? rnFastDrawableLimit(b,depth,arrival,wait,shown) :
        rnDrawableLimit(b,depth,arrival,wait,pending);
}
