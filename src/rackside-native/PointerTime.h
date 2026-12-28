// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Pointer.h"
#include "LocalArrow.h"
#include <stdbool.h>
#include <stdlib.h>

// Only the existing in-memory pointer trail knows any coordinates. The
// render job carries eligible submission times, never key or click data.
enum { RNMotionCapacity=192, RNMotionAgeUS=30000000, RNMotionDeadlineUS=500000 };
typedef struct {
    uint64_t sent[RNPointerCapacity];
    bool enabled,cover,track,fast;
    RNArrowLocation reference;
    uint32_t signature;
    RNPointerKind priorKind;
} RNPointerBatch;
typedef struct { uint64_t sent,received,shown; bool fromChange; } RNPointerTrip;
typedef struct { uint32_t appeared,disappeared; } RNMotionScore;
// A nonstandard pointer counts only when one small contrast pattern
// disappears at an older position and another appears at the new one.
// Rank every location before checking the input timestamp. Otherwise
// a better but ineligible location can leak a match to its neighbor.
// Ambiguous estimates never change or erase the visible cursor.
static inline unsigned RNMovingPoint(const RNMotionScore *scores,const uint64_t *times,unsigned count) {
    if (!scores || !times || count<2 || count>RNPointerCapacity) return RNPointerCapacity;
    unsigned best=0,prior=0,peak=0,second=0;
    for (unsigned i=0;i<count;i++) {
        unsigned score=scores[i].appeared;
        if (score>peak) { second=peak;peak=score;best=i; }
        else if (score>second) second=score;
        if (scores[i].disappeared>scores[prior].disappeared) prior=i;
    }
    // Motion scores are bounded by 210. Require a clear match on each
    // side and a runner-up no stronger than 60% of the arrival peak.
    if (peak<100 || scores[prior].disappeared<100 || prior<=best || !times[best] ||
        5u*second>3u*peak) return RNPointerCapacity;
    return best;
}
typedef struct {
    uint64_t lastSent,updated[RNMotionCapacity];
    uint32_t elapsed[RNMotionCapacity];
    bool changed[RNMotionCapacity];
    uint64_t lastMotion;
    unsigned next,moves,probed,local,checked;
} RNMotionHistory;
typedef struct { unsigned count; double median, p95; unsigned changed,moves,probed,local,checked; } RNMotionReading;

static inline bool RNMotionCommit(RNMotionHistory *h,RNPointerTrip t) {
    if (!t.sent || t.sent<=h->lastSent || t.received<=t.sent || t.shown<t.received ||
        t.shown-t.sent>RNMotionDeadlineUS) return false;
    h->lastSent=t.sent;
    h->updated[h->next]=t.shown;
    h->changed[h->next]=t.fromChange;
    h->elapsed[h->next]=(uint32_t)(t.shown-t.sent);
    h->next=(h->next+1)%RNMotionCapacity;
    return true;
}
static inline int rnMotionOrder(const void *a,const void *b) {
    uint32_t x=*(const uint32_t *)a,y=*(const uint32_t *)b;
    return (x>y)-(x<y);
}
static inline RNMotionReading RNMotionRead(const RNMotionHistory *h,uint64_t now) {
    uint32_t u[RNMotionCapacity];
    unsigned count=0,changed=0;
    for (unsigned i=0;i<RNMotionCapacity;i++) {
        if (h->updated[i] && h->updated[i]<=now && now-h->updated[i]<=RNMotionAgeUS) {
            u[count++]=h->elapsed[i];
            changed+=h->changed[i];
        }
    }
    if (!count) return (RNMotionReading){.moves=h->moves,.probed=h->probed,.local=h->local,.checked=h->checked};
    qsort(u,count,sizeof(*u),rnMotionOrder);
    return (RNMotionReading){count,(u[(count-1)/2]+u[count/2])/2000.,
        u[(count*95+99)/100-1]/1000.,changed,h->moves,h->probed,h->local,h->checked};
}
// The shader tests a ±2 px neighborhood. Do not credit a new movement
// that could still match a recent older position or a frame already here.
static inline void RNPrepareMotion(RNPointerBatch *batch,const RNPointerTrail *trail,
                                    unsigned count,uint64_t received,uint64_t now) {
    batch->enabled=false;
    if (!count || count>trail->count || count>RNPointerCapacity) return;
    for (unsigned i=0;i<count;i++) {
        uint64_t t=trail->measured[i];
        batch->sent[i]=0;
        if (!t || t>=received || t>now || now-t>RNMotionDeadlineUS) continue;
        bool clear=true;
        for(unsigned j=i+1;j<trail->count;j++) {
            if (now<trail->leftAt[j] || now-trail->leftAt[j]>RNMotionDeadlineUS) break;
            if (abs(trail->points[i].x-trail->points[j].x)<=4 &&
                abs(trail->points[i].y-trail->points[j].y)<=4) { clear=false; break; }
        }
        if (clear) { batch->sent[i]=t; batch->enabled=true; }
    }
}
