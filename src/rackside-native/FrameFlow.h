// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>

// Timings only. DECODE_UNIT.receiveTimeUs has its own origin, so only
// differences within that clock are valid. Never retain surfaces or content.
typedef struct {
    uint64_t input, received, decoded, gpu;
    uint32_t frame;
} RNFlowMark;

typedef struct {
    uint64_t when, interval, input, received, decoded, afterGPU;
    unsigned missing;
} RNFrameGap;
typedef struct { RNFrameGap longest; unsigned count, intervals; } RNFlowSummary;

enum { RNFlowSlots=256 };
typedef struct {
    RNFlowMark slot[RNFlowSlots];
    uint64_t sequence, start, last, time;
    unsigned rate;
    bool visible;
} RNFrameFlow;

// A resize, throttle change or hidden display must not count as a freeze.
// The sequence never rewinds. Late callbacks from an old epoch are ignored.
static inline void RNFlowObserve(RNFrameFlow *s,bool visible,unsigned displayFPS) {
    if (s->visible==visible && s->rate==displayFPS) return;
    s->visible=visible;
    s->rate=displayFPS;
    s->start=s->sequence;
    s->last=s->time=0;
}
// An occluded video layer can stop reporting presentations while a
// corner of its window is still visible to AppKit. If a full statistics
// bucket has GPU work but no screen feedback, the next displayed frame
// starts a new observation. Retain real stream gaps with no GPU work.
static inline void RNFlowSampleEnd(RNFrameFlow *s,unsigned shown,unsigned gpuSamples) {
    if (!s->visible || shown || !gpuSamples) return;
    s->start=s->sequence;
    s->last=s->time=0;
}
static inline uint64_t RNFlowReceive(RNFrameFlow *s,uint32_t frame,uint64_t first,uint64_t now) {
    if (!s->visible) return 0;
    uint64_t id=++s->sequence;
    s->slot[id%RNFlowSlots]=(RNFlowMark){.input=first,.received=now,.frame=frame};
    return id;
}
static inline bool RNFlowKnown(const RNFrameFlow *s,uint64_t id) {
    return id>s->start && id<=s->sequence && s->sequence-id<RNFlowSlots;
}
static inline void RNFlowDecode(RNFrameFlow *s,uint64_t id,uint64_t time) {
    if (RNFlowKnown(s,id)) s->slot[id%RNFlowSlots].decoded=time;
}
static inline void RNFlowGPU(RNFrameFlow *s,uint64_t id,uint64_t time) {
    if (RNFlowKnown(s,id)) s->slot[id%RNFlowSlots].gpu=time;
}
static inline uint64_t RNFlowThreshold(unsigned fps) {
    return fps && fps<40 ? (2000000u+fps-1)/fps : 50000;
}
static inline uint64_t RNFlowMax(uint64_t a,uint64_t b) { return a>b ? a : b; }

// Called under the existing per-video statistics lock. Most frames use the
// constant-time path. Inspect individual input gaps only on a long interval.
// Taking the endpoint difference would mislabel coalesced frames or a local
// display stall as a network outage.
static inline bool RNFlowShow(RNFrameFlow *s,uint64_t id,uint64_t when,RNFlowSummary *out) {
    if (!s->visible || !RNFlowKnown(s,id) || id<=s->last || when<=s->time) return false;
    uint64_t previous=s->last,delta=when-s->time;
    s->last=id;
    s->time=when;
    if (!previous) return false;
    ++out->intervals;
    if (delta<=RNFlowThreshold(s->rate)) return false;
    ++out->count;
    if (delta<=out->longest.interval) return true;
    RNFrameGap gap={.when=when,.interval=delta};
    RNFlowMark current=s->slot[id%RNFlowSlots];
    if (current.gpu>=current.received && current.gpu && current.gpu<=when)
        gap.afterGPU=when-current.gpu;
    if (RNFlowKnown(s,previous)) {
        bool input=true,decoded=true;
        RNFlowMark a=s->slot[previous%RNFlowSlots];
        for (uint64_t i=previous+1;i<=id;i++) {
            RNFlowMark b=s->slot[i%RNFlowSlots];
            if (a.input && b.input>=a.input) gap.input=RNFlowMax(gap.input,b.input-a.input);
            else input=false;
            if (b.received>=a.received) gap.received=RNFlowMax(gap.received,b.received-a.received);
            if (a.decoded && b.decoded>=a.decoded) gap.decoded=RNFlowMax(gap.decoded,b.decoded-a.decoded);
            else decoded=false;
            uint32_t step=b.frame-a.frame;
            if (step>1 && step<10000) gap.missing+=step-1;
            a=b;
        }
        if (!input) gap.input=0;
        if (!decoded) gap.decoded=0;
    }
    out->longest=gap;
    return true;
}
