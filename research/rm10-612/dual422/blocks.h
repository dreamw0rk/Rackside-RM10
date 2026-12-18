// SPDX-License-Identifier: GPL-2.0
#pragma once
#include "extension.h"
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
    } else if(memcmp(prior,uv,GRID_WIDTH*GRID_HEIGHT)) {
        for(int row=0;row<GRID_ROWS;row++) {
            int start=row*GRID_Y*GRID_WIDTH;
            int rows=grid_span(GRID_HEIGHT-row*GRID_Y,GRID_Y);
            if(!memcmp(prior+start,uv+start,rows*GRID_WIDTH)) continue;
            for(int col=0;col<GRID_COLS;col++) {
                int i=row*GRID_COLS+col;
                for(int y=0;y<rows;y++) {
                    int off=start+y*GRID_WIDTH+col*GRID_X;
                    if(!memcmp(prior+off,uv+off,grid_span(GRID_WIDTH-col*GRID_X,GRID_X))) continue;
                    grid_set(g->valid,i,0);
                    g->changed[i]=sof;
                    break;
                }
            }
            memcpy(prior+start,uv+start,rows*GRID_WIDTH);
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
