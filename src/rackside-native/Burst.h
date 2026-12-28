// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Optional 120 Hz path only. A long gap followed by a cluster of contiguous
// decode units means an older picture may be ready a fraction of a millisecond
// before the wanted one. No extra decoded-frame queue, never wait for the wire.
enum { RNBurstGapUS=20000, RNBurstBudgetUS=1000, RNBurstEndUS=3200 };
typedef struct {
    uint64_t previous, origin;
    uint32_t newest, first;
    bool armed;
} RNBurst;

static inline void RNBurstReceive(RNBurst *s,bool enabled,uint32_t n,uint64_t t) {
    if (!enabled) { *s=(RNBurst){0};return; }
    uint64_t delta=t-s->previous;
    bool next=s->previous && t>=s->previous && n-s->newest==1;
    if (next && delta>=RNBurstGapUS && delta<=250000) {
        s->first=n;
        s->origin=t;
        s->armed=true;
    } else if (!next || delta>1000 || t-s->origin>2200 || n-s->first>7) {
        s->armed=false;
    }
    s->previous=t;
    s->newest=n;
}

// Consume at most one budget per burst, only if a newer complete unit is
// already with VideoToolbox. Time spent acquiring a drawable counts as well.
static inline unsigned RNBurstAllowance(RNBurst *s,uint32_t candidate,uint64_t now) {
    if (!s->armed || now<s->previous || candidate-s->first>s->newest-s->first) return 0;
    if (candidate==s->newest) return 0;
    s->armed=false;
    uint64_t age=now-s->origin;
    if (age>=RNBurstEndUS) return 0;
    unsigned left=RNBurstEndUS-(unsigned)age;
    return left>RNBurstBudgetUS ? RNBurstBudgetUS : left;
}
