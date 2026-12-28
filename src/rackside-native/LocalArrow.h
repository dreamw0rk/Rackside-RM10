// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Pointer.h"
#include <stdbool.h>

// A conservative, optional classifier for ordinary monochrome desktop
// arrows with a slightly different notch, scale, outline or shadow.
// Independent of the timestamp matcher. No observations go to the network.
enum { RNArrowRows=52, RNArrowDiscovery=1u<<30, RNArrowLifeUS=300000 };
typedef struct { uint32_t x,y,width,height; } RNArrowLocation;
typedef struct {
    RNArrowLocation sample;
    uint64_t rows[RNArrowRows];
} RNArrowContour;
// The minimum and maximum identify the *physical* contour, not the
// candidate number. Nearby entries can point to one identical shape.
typedef struct {
    uint32_t winner,minOrigin,maxOrigin,reserved;
    RNArrowContour candidates[RNPointerCapacity];
} RNArrowResult;

// Byte layout shared with PointerPlan in Video.metal. A GPU decision
// belongs to one drawable and is never a command to change NSCursor.
typedef struct {
    RNArrowLocation sample;
    uint32_t kind,move,index,scale4;
    uint32_t width,height,refX,refY;
    int32_t dx,dy;
    uint32_t reserved[2];
} RNPointerPlan;
typedef struct {
    RNArrowLocation sample;
    uint64_t received;
    RNPointerKind kind;
    bool trusted;
} RNArrowHistory;
static inline unsigned RNArrowDistance(unsigned a,unsigned b) { return a>b?a-b:b-a; }
static inline bool RNArrowSame(RNArrowLocation a,RNArrowLocation b) {
    return RNArrowDistance(a.width,b.width)<=2 && RNArrowDistance(a.height,b.height)<=2;
}
static inline bool RNArrowValid(RNArrowLocation p,RNPointerKind kind) {
    if (kind==RNContourArrow) return p.width>=7 && p.width<=26 && p.height>=12 && p.height<=39;
    return kind>=RNArrow && kind<=RNCross && p.width>=7 && p.width<=30 && p.height>=15 && p.height<=38;
}
static inline uint32_t RNArrowSignature(const RNArrowHistory *h,uint64_t now) {
    if (!h->trusted || now<h->received || now-h->received>RNArrowLifeUS) return 0;
    return h->sample.width|(h->sample.height<<8);
}
static inline void RNObservePointer(RNArrowHistory *h,RNArrowLocation found,
                                    RNPointerKind kind,uint64_t received) {
    // A missing, ambiguous or differently shaped cursor cancels permission
    // to move it. Late reports cannot revive an older observation.
    if (!received || received<=h->received) return;
    if (!RNArrowValid(found,kind)) {
        *h=(RNArrowHistory){.received=received};
        return;
    }
    bool same=h->kind==kind && h->received && received-h->received<=RNArrowLifeUS &&
              RNArrowSame(found,h->sample);
    bool moved=same && (RNArrowDistance(found.x,h->sample.x)>=9 ||
                       RNArrowDistance(found.y,h->sample.y)>=9);
    if (!same) { h->sample=found;h->trusted=false; }
    else if (moved) { h->trusted=true;h->sample=found; }
    h->kind=kind;
    h->received=received;
}
