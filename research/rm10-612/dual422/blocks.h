// SPDX-License-Identifier: GPL-2.0
#pragma once
#include "extension.h"
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#ifdef RM10_MAIN_GEOMETRY
enum { GRID_WIDTH=W, GRID_HEIGHT=H };
#else
enum { GRID_WIDTH=GRID_X*GRID_COLS, GRID_HEIGHT=GRID_Y*GRID_ROWS };
#endif
static inline int grid_span(int left,int step) { return left<step?left:step; }
struct grid {
    int64_t changed[GRID_COUNT],last,attempt;
    uint8_t valid[GRID_BYTES],steady[GRID_BYTES];
    unsigned usable,stable;
};

// 'prior' holds only NV16 chroma. A dirty tile stays invalid even if the
// source later returns to the same value. Only a new IDR can revalidate it.
static inline void grid_observe(struct grid *g,uint8_t *prior,const uint8_t *uv,
                                int64_t sof,int64_t settle_ns) {
    int reset=!g->last || sof<=g->last || sof-g->last>100000000LL;
    g->last=sof;
    if(reset) {
        memcpy(prior,uv,GRID_WIDTH*GRID_HEIGHT);
        memset(g->valid,0,GRID_BYTES);
        for(int i=0;i<GRID_COUNT;i++) g->changed[i]=sof;
    } else {
        for(int row=0;row<GRID_ROWS;row++) {
            size_t start=(size_t)row*GRID_Y*GRID_WIDTH;
            int rows=grid_span(GRID_HEIGHT-row*GRID_Y,GRID_Y);
            size_t band=(size_t)rows*GRID_WIDTH;
            if(!memcmp(prior+start,uv+start,band)) continue;
            uint8_t dirty[GRID_COLS]={0};
            for(int y=0;y<rows;y++) {
                size_t line=start+(size_t)y*GRID_WIDTH;
                uint8_t *p=prior+line;
                const uint8_t *u=uv+line;
#ifdef __ARM_NEON
                _Static_assert(GRID_X==64,"NEON tile width");
                for(int col=0;col<GRID_WIDTH/64;col++) {
                    int x=col*64;
                    uint8x16_t p0=vld1q_u8(p+x),u0=vld1q_u8(u+x);
                    uint8x16_t p1=vld1q_u8(p+x+16),u1=vld1q_u8(u+x+16);
                    uint8x16_t p2=vld1q_u8(p+x+32),u2=vld1q_u8(u+x+32);
                    uint8x16_t p3=vld1q_u8(p+x+48),u3=vld1q_u8(u+x+48);
                    uint8x16_t diff=vorrq_u8(vorrq_u8(veorq_u8(p0,u0),veorq_u8(p1,u1)),
                                             vorrq_u8(veorq_u8(p2,u2),veorq_u8(p3,u3)));
#ifdef __aarch64__
                    int changed=vmaxvq_u32(vreinterpretq_u32_u8(diff))!=0;
#else
                    int changed=vget_lane_u64(vreinterpret_u64_u8(vorr_u8(vget_low_u8(diff),vget_high_u8(diff))),0)!=0;
#endif
                    if(changed) {
                        vst1q_u8(p+x,u0);
                        vst1q_u8(p+x+16,u1);
                        vst1q_u8(p+x+32,u2);
                        vst1q_u8(p+x+48,u3);
                        dirty[col]=1;
                    }
                }
                if(GRID_WIDTH%64) {
                    int x=(GRID_WIDTH/64)*64;
                    size_t rem=(size_t)(GRID_WIDTH-x);
                    if(memcmp(p+x,u+x,rem)) {
                        memcpy(p+x,u+x,rem);
                        dirty[GRID_COLS-1]=1;
                    }
                }
#else
                for(int col=0;col<GRID_COLS;col++) {
                    int x=col*GRID_X;
                    size_t span=(size_t)grid_span(GRID_WIDTH-x,GRID_X);
                    if(memcmp(p+x,u+x,span)) {
                        memcpy(p+x,u+x,span);
                        dirty[col]=1;
                    }
                }
#endif
            }
            for(int col=0;col<GRID_COLS;col++) {
                if(dirty[col]) {
                    int i=row*GRID_COLS+col;
                    grid_set(g->valid,i,0);
                    g->changed[i]=sof;
                }
            }
        }
    }
    g->stable=g->usable=0;
    for(int i=0;i<GRID_COUNT;i++) {
        int stable=sof-g->changed[i]>=settle_ns;
        grid_set(g->steady,i,stable);
        g->stable+=stable;
        g->usable+=grid_has(g->valid,i);
    }
}
static inline int grid_due(struct grid *g,int64_t repeat_ns) {
    int64_t age=g->last-g->attempt;
    if(!g->stable || (g->attempt && age<500000000LL)) return 0;
    return !g->usable || age>=repeat_ns || (g->stable==GRID_COUNT && g->usable<GRID_COUNT)
        || g->stable>=g->usable+8;
}
// Use neutral residuals outside the stable region, including in the packed
// 4:2:0 chroma plane of the auxiliary access unit.
static inline void grid_neutral(uint8_t *packed,const uint8_t *steady) {
    for(int i=0;i<GRID_COUNT;i++) if(!grid_has(steady,i)) {
        int x=i%GRID_COLS*GRID_X, top=i/GRID_COLS*(GRID_Y/2);
        int span=grid_span(GRID_WIDTH-x,GRID_X);
        for(int y=top;y<top+GRID_Y/2 && y<GRID_HEIGHT/2;y++) {
            uint8_t *p=packed+y*GRID_WIDTH;
            if(y<GRID_HEIGHT/3) {
                memset(p+x/2,128,span/2);
                memset(p+GRID_WIDTH/2+x/2,128,span/2);
            } else memset(p+x,128,span);
        }
    }
}
