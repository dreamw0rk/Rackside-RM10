// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>

// Same layout as the Metal candidate index: point, shape, scale, dx, dy.
typedef enum { RNRemotePointer=0, RNArrow, RNBeam, RNCross, RNContourArrow } RNPointerKind;
enum { RNPointerCapacity=32, RNPerShape=25*5, RNPointerVariants=3*RNPerShape };
static inline RNPointerKind RNPointerResult(uint32_t hit,unsigned count) {
    return hit<count*RNPointerVariants ?
        (RNPointerKind)(1+(hit%RNPointerVariants)/RNPerShape) : RNRemotePointer;
}
typedef struct { int32_t x,y; } RNPoint;
typedef struct {
    RNPoint points[RNPointerCapacity];
    uint64_t leftAt[RNPointerCapacity],measured[RNPointerCapacity];
    unsigned count,width,height;
    uint64_t epoch;
} RNPointerTrail;
static inline void RNResetTrail(RNPointerTrail *t){
    uint64_t epoch=t->epoch+1;
    memset(t,0,sizeof(*t));
    t->epoch=epoch;
}
// Include the old stationary point briefly when a jump ends a long pause.
// The time limit applies to departed positions, never to the latest target.
static inline void RNRecordPoint(RNPointerTrail *t,int x,int y,unsigned w,unsigned h,uint64_t now){
    if(t->width!=w || t->height!=h) RNResetTrail(t);
    t->width=w; t->height=h;
    if(x<0 || y<0 || (unsigned)x>=w || (unsigned)y>=h) { RNResetTrail(t); return; }
    if(t->count && t->points[0].x==x && t->points[0].y==y) return;
    // Coalesce very high polling rates without losing the most recent point.
    if(t->count<2 || now-t->leftAt[1]>=4000) {
        if(t->count<RNPointerCapacity) t->count++;
        memmove(t->points+1,t->points,(t->count-1)*sizeof(RNPoint));
        memmove(t->leftAt+1,t->leftAt,(t->count-1)*sizeof(uint64_t));
        memmove(t->measured+1,t->measured,(t->count-1)*sizeof(uint64_t));
        t->leftAt[1]=now;
    }
    t->measured[0]=0;
    t->points[0]=(RNPoint){x,y};
}
static inline unsigned RNReadTrail(const RNPointerTrail *t,RNPoint *out,unsigned w,unsigned h,uint64_t now){
    if(t->width!=w || t->height!=h || !t->count) return 0;
    unsigned n=1;
    while(n<t->count && now>=t->leftAt[n] && now-t->leftAt[n]<=130000) n++;
    memcpy(out,t->points,n*sizeof(*out));
    return n;
}
