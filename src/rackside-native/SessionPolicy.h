// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "FrameFlow.h"

// Main-thread state. A transport handshake alone never refills the budget.
enum { RNMaxRetries=5 };
typedef struct { unsigned tries, goodSeconds, silent; } RNReconnectState;
static inline unsigned RNNextDelay(RNReconnectState *r) {
    static const unsigned delay[RNMaxRetries]={1,2,4,8,15};
    if (r->tries>=RNMaxRetries) return 0;
    r->goodSeconds=r->silent=0;
    return delay[r->tries++];
}
static inline bool RNSilent(RNReconnectState *r,bool received) {
    if (!received) { r->goodSeconds=0; return ++r->silent>=5; }
    r->silent=0;
    if (++r->goodSeconds>=20) r->tries=0;
    return false;
}
// A transport recovery may lower the requested rate, but never renegotiates
// during a healthy session or overwrites the user's ceiling.
typedef struct { unsigned pressure, healthy, ceiling; } RNNetwork;
static inline void RNNetworkStep(RNNetwork *n,bool enabled,bool trouble,bool healthy,unsigned rate) {
    if (!enabled) { *n=(RNNetwork){0}; return; }
    if (trouble) {
        n->healthy=0;
        if (++n->pressure==3) n->ceiling=rate>10 ? rate-10 : 10;
    } else {
        n->pressure=0;
        if (healthy && ++n->healthy>=10) *n=(RNNetwork){0};
        if (!healthy) n->healthy=0;
    }
}
static inline unsigned RNRecoveryRate(const RNNetwork *n,unsigned rate,bool enabled) {
    return enabled && n->ceiling && n->ceiling<rate ? n->ceiling : rate;
}
static inline bool RNCanClose(bool launched,bool online,bool interrupted,int rc) {
    // The server's cancel endpoint is global. Never issue it on a lost
    // transport or after a failed handshake that could have timed out.
    return launched && !interrupted && !rc && online;
}
typedef struct { unsigned slow, steady; bool base; } RNQuality;
static inline bool RNQualityStep(RNQuality *q,bool enabled,bool overloaded,bool healthy) {
    if (!enabled) { *q=(RNQuality){0}; return false; }
    if (!q->base) {
        q->slow=overloaded ? q->slow+1 : 0;
        if (q->slow>=3) { q->base=true; q->steady=0; }
    } else {
        q->steady=healthy ? q->steady+1 : 0;
        if (q->steady>=10) *q=(RNQuality){0};
    }
    return q->base;
}

enum { RNHost, RNAssembly, RNDecode, RNQueue, RNGPU, RNClient, RNShown, RNStages };
typedef struct { uint32_t us[128]; unsigned count; } RNMetric;
typedef struct {
    RNMetric stages[RNStages];
    unsigned arrived, gaps, stalls, shown, detailed;
    // Completion and presentation are independent callbacks. A callback
    // with a zero timestamp is different from not receiving a callback.
    unsigned gpuDone, gpuErrors, unconfirmed;
    RNFlowSummary flow;
} RNBucket;
static inline void RNPush(RNMetric *s,uint64_t start,uint64_t end) {
    if (end<start || end-start>5000000 || s->count>=128) return;
    s->us[s->count++]=(uint32_t)(end-start);
}
static inline int RNCompareUS(const void *a,const void *b) {
    uint32_t x=*(const uint32_t *)a,y=*(const uint32_t *)b;
    return (x>y)-(x<y);
}
static inline double RNPercentile(RNMetric *s,unsigned pct) {
    if (!s->count || pct>100 || !pct) return -1;
    qsort(s->us,s->count,sizeof(s->us[0]),RNCompareUS);
    return s->us[(s->count*pct+99)/100-1]/1000.;
}
