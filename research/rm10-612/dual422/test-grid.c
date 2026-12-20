// SPDX-License-Identifier: GPL-2.0
#ifdef RM10_WIDTH
enum { W=RM10_WIDTH, H=RM10_HEIGHT };
#define RM10_MAIN_GEOMETRY
#endif
#include "blocks.h"
#undef NDEBUG
#include <assert.h>
static uint8_t prior[GRID_WIDTH*GRID_HEIGHT],ref_prior[sizeof(prior)],frame[sizeof(prior)],packed[sizeof(prior)/2];

static void grid_observe_ref(struct grid *g,uint8_t *p,const uint8_t *uv,
                             int64_t sof,int64_t settle_ns) {
    int reset=!g->last || sof<=g->last || sof-g->last>100000000LL;
    g->last=sof;
    if(reset) {
        memcpy(p,uv,GRID_WIDTH*GRID_HEIGHT);
        memset(g->valid,0,GRID_BYTES);
        for(int i=0;i<GRID_COUNT;i++) g->changed[i]=sof;
    } else if(memcmp(p,uv,GRID_WIDTH*GRID_HEIGHT)) {
        for(int row=0;row<GRID_ROWS;row++) {
            int start=row*GRID_Y*GRID_WIDTH;
            int rows=grid_span(GRID_HEIGHT-row*GRID_Y,GRID_Y);
            if(!memcmp(p+start,uv+start,rows*GRID_WIDTH)) continue;
            for(int col=0;col<GRID_COLS;col++) {
                int i=row*GRID_COLS+col;
                for(int y=0;y<rows;y++) {
                    int off=start+y*GRID_WIDTH+col*GRID_X;
                    if(!memcmp(p+off,uv+off,grid_span(GRID_WIDTH-col*GRID_X,GRID_X))) continue;
                    grid_set(g->valid,i,0);
                    g->changed[i]=sof;
                    break;
                }
            }
            memcpy(p+start,uv+start,rows*GRID_WIDTH);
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

static void assert_same_grid(const struct grid *a,const struct grid *b) {
    assert(a->last==b->last && a->attempt==b->attempt);
    assert(a->usable==b->usable && a->stable==b->stable);
    assert(!memcmp(a->changed,b->changed,sizeof(a->changed)));
    assert(!memcmp(a->valid,b->valid,GRID_BYTES));
    assert(!memcmp(a->steady,b->steady,GRID_BYTES));
    assert(!memcmp(prior,ref_prior,sizeof(prior)));
}

int main(void) {
    struct grid g={0},ref={0};
    for(int i=0;i<=10;i++) {
        int64_t t=1000000000LL+17000000LL*i;
        grid_observe(&g,prior,frame,t,150000000);
        grid_observe_ref(&ref,ref_prior,frame,t,150000000);
        assert_same_grid(&g,&ref);
    }
    assert(grid_due(&g,5000000000LL) && g.stable==GRID_COUNT);
    memcpy(g.valid,g.steady,GRID_BYTES);
    memcpy(ref.valid,ref.steady,GRID_BYTES);
    g.attempt=ref.attempt=g.last;
    for(int i=0;i<32;i++) {
        frame[0]^=255;
        frame[sizeof(frame)-1]^=1;
        int64_t t=g.last+17000000;
        grid_observe(&g,prior,frame,t,150000000);
        grid_observe_ref(&ref,ref_prior,frame,t,150000000);
        assert_same_grid(&g,&ref);
        assert(g.usable==GRID_COUNT-2 && g.stable==g.usable && !grid_due(&g,5000000000LL));
        assert(!grid_has(g.valid,0) && !grid_has(g.valid,GRID_COUNT-1));
    }
#ifndef RM10_WIDTH
    grid_neutral(packed,g.steady);
    assert(packed[0]==128 && packed[1152]==128 && packed[32]==0 && packed[sizeof(packed)-1]==128);
    for(int i=0;i<10;i++) {
        int64_t t=g.last+17000000;
        grid_observe(&g,prior,frame,t,150000000);
        grid_observe_ref(&ref,ref_prior,frame,t,150000000);
        assert_same_grid(&g,&ref);
    }
    assert(grid_due(&g,5000000000LL) && g.stable==GRID_COUNT && g.usable==GRID_COUNT-2);
    static uint8_t wire[SEI_LIMIT],data[DETAIL_LIMIT],dst[DETAIL_LIMIT],mask[GRID_BYTES];
    size_t sz=grid_sei(wire,sizeof(wire),0x80000001,data,sizeof(data),g.valid),n;
    uint32_t gen;
    int partial=0;
    assert(sz && read_grid(wire+4,sz-4,&gen,dst,&n,mask,&partial));
    assert(partial && n==sizeof(data) && !memcmp(dst,data,n) && !memcmp(mask,g.valid,GRID_BYTES));
    assert(!read_detail(wire+4,sz-4,&gen,dst,&n));
    assert(!read_grid(wire+4,sz-5,&gen,dst,&n,mask,&partial));
#else
    (void)packed;
#endif
    // Check single-byte edits across tile edges, last column (tail on 3440),
    // bottom partial row (on 1920x1080), and multi-tile bands plus reverts.
    const size_t offsets[]={
        0, 63, 64, 65,
        (size_t)(GRID_WIDTH-1),
        (size_t)(GRID_WIDTH*15+127),
        (size_t)(GRID_WIDTH*GRID_Y+64),
        (size_t)(GRID_WIDTH*(GRID_HEIGHT/2)+GRID_WIDTH/2+17),
        (size_t)(GRID_WIDTH*(GRID_HEIGHT-1)),
        sizeof(frame)-17, sizeof(frame)-1
    };
    for(size_t k=0;k<sizeof(offsets)/sizeof(offsets[0]);k++) {
        frame[offsets[k]]^=(uint8_t)(k+1);
        int64_t t=g.last+17000000;
        grid_observe(&g,prior,frame,t,150000000);
        grid_observe_ref(&ref,ref_prior,frame,t,150000000);
        assert_same_grid(&g,&ref);
        // Revert the same byte and ensure changed/valid remain bit-exact.
        frame[offsets[k]]^=(uint8_t)(k+1);
        t=g.last+17000000;
        grid_observe(&g,prior,frame,t,150000000);
        grid_observe_ref(&ref,ref_prior,frame,t,150000000);
        assert_same_grid(&g,&ref);
    }
    // Multi-tile edit spanning multiple bands in one frame.
    frame[10]^=0x55;
    frame[GRID_WIDTH*3+GRID_WIDTH-3]^=0x33;
    frame[GRID_WIDTH*(GRID_Y+5)+130]^=0xaa;
    frame[GRID_WIDTH*(GRID_HEIGHT-1)+GRID_WIDTH-48]^=0x77;
    grid_observe(&g,prior,frame,g.last+17000000,150000000);
    grid_observe_ref(&ref,ref_prior,frame,ref.last+17000000,150000000);
    assert_same_grid(&g,&ref);

    grid_observe(&g,prior,frame,g.last+100000001,150000000);
    grid_observe_ref(&ref,ref_prior,frame,ref.last+100000001,150000000);
    assert_same_grid(&g,&ref);
    assert(!g.usable && !g.stable);
    return 0;
}
