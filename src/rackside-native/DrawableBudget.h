// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

// Called on the serial render queue. A limit of 3 is a short recovery
// window, not a queue of three decoded frames. The normal maximum is 2.
typedef struct {
    uint64_t previous;
    unsigned target, stalls, age, quiet, behind, cooldown;
} RNDrawableBudget;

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
