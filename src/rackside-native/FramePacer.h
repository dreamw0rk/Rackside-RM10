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
    unsigned recovery, deferred, backoff;
} FramePacer;

static inline unsigned decidePace(FramePacer *s, uint32_t number, uint64_t arrival,
                                  uint64_t submit, uint64_t shownArrival) {
    uint64_t prev=s->lastArrival;
    bool consecutive=number-s->lastFrame==1u;
    s->lastArrival=arrival;
    s->lastFrame=number;
    if (!prev || !consecutive || arrival<=prev || arrival-prev>4*RNFrameUS || submit<arrival) {
        s->jitter=s->recovery=s->deferred=s->backoff=0;
        return RNRestart;
    }
    unsigned delta=(unsigned)(arrival-prev);
    unsigned error=delta<RNFrameUS ? RNFrameUS-delta : delta-RNFrameUS;
    // Smooth the absolute deviation over ~16 frames. An isolated missed
    // input frame can only add 500 us to the jitter estimate.
    s->jitter=(15*s->jitter+(error>8000 ? 8000 : error)+8)/16;
    // Ignore ordinary +/- 1 ms fluctuations. Enter recovery on a burst
    // > 2 deviations early (at least 2.5 ms), capped to retain sensitivity
    // to a half-frame interval even after a badly disturbed sequence.
    unsigned deadband=2*s->jitter;
    if (deadband<2500) deadband=2500;
    if (deadband>6000) deadband=6000;
    bool early=delta+deadband<RNFrameUS;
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
    if (delta>RNFrameUS+4000 || submit-arrival>=5000) {
        s->deferred=s->recovery=0;
        return flags|RNUrgent;
    }
    if (early || (busy && s->jitter>=250)) s->recovery=1;
    else if (s->recovery) { flags|=RNRecovery; --s->recovery; }
    if (flags && (early || s->jitter>=250)) flags|=RNAfterGPU;
    s->deferred=(flags&RNAfterGPU) ? s->deferred+1 : 0;
    return flags;
}
