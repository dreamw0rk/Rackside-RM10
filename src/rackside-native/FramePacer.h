// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

// Local monotonic microseconds. Only the serial render queue writes this
// state. The supported RM10 source runs at 60000/1001 fps.
enum { RNFrameUS=16683 };
enum {
    RNEarly=1, RNOutstanding=2, RNRecovery=4, RNUrgent=8, RNRestart=16,
    RNAfterGPU=32, RNOrdered=64, RNBackoff=128
};
typedef struct {
    uint64_t lastArrival;
    uint32_t lastFrame, jitter;
    unsigned recovery, deferred, backoff, frameUS;
} FramePacer;

static inline unsigned decidePace(FramePacer *s, uint32_t number, uint64_t arrival,
                                  uint64_t submit, uint64_t shownArrival) {
    unsigned frameUS=s->frameUS ? s->frameUS : RNFrameUS;
    unsigned maxErr=frameUS<12000 ? 4000u : 8000u;
    unsigned minDead=frameUS<12000 ? 1250u : 2500u;
    unsigned maxDead=frameUS<12000 ? 3000u : 6000u;
    unsigned urgentGap=frameUS<12000 ? 2500u : 4000u;
    uint64_t prev=s->lastArrival;
    bool consecutive=number-s->lastFrame==1u;
    s->lastArrival=arrival;
    s->lastFrame=number;
    if (!prev || !consecutive || arrival<=prev || arrival-prev>4*frameUS || submit<arrival) {
        s->jitter=s->recovery=s->deferred=s->backoff=0;
        return RNRestart;
    }
    unsigned delta=(unsigned)(arrival-prev);
    unsigned error=delta<frameUS ? frameUS-delta : delta-frameUS;
    // Smooth the absolute deviation over ~16 frames. An isolated missed
    // input frame can only add 500 us (250 us at 120 Hz) to the jitter estimate.
    s->jitter=(15*s->jitter+(error>maxErr ? maxErr : error)+8)/16;
    // Ignore ordinary fluctuations. Enter recovery on a burst
    // > 2 deviations early, capped to retain sensitivity
    // to a half-frame interval even after a badly disturbed sequence.
    unsigned deadband=2*s->jitter;
    if (deadband<minDead) deadband=minDead;
    if (deadband>maxDead) deadband=maxDead;
    bool early=delta+deadband<frameUS;
    bool busy=shownArrival<prev;
    unsigned flags=(early ? RNEarly : 0u)|(busy ? RNOutstanding : 0u);
    // A presentation still outstanding after a deferred submission must
    // not continuously re-arm itself. Require 12 clear observations before
    // trying again. Bound the run even if a burst has no late callbacks.
    if ((busy && s->deferred) || s->deferred>=3) s->backoff=12;
    if (s->backoff) {
        s->backoff=busy ? 12 : s->backoff-1;
        s->deferred=s->recovery=0;
        return flags|RNBackoff;
    }
    // Never spend a further refresh period waiting after a gap or slow decode.
    if (delta>frameUS+urgentGap || submit-arrival>=5000) {
        s->deferred=s->recovery=0;
        return flags|RNUrgent;
    }
    if (early || (busy && s->jitter>=250)) s->recovery=1;
    else if (s->recovery) { flags|=RNRecovery; --s->recovery; }
    if (flags && (early || s->jitter>=250)) flags|=RNAfterGPU;
    s->deferred=(flags&RNAfterGPU) ? s->deferred+1 : 0;
    return flags;
}
