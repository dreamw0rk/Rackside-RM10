// SPDX-License-Identifier: GPL-2.0
#include "blocks.h"
#undef NDEBUG
#include <assert.h>
static uint8_t prior[GRID_WIDTH*GRID_HEIGHT],frame[sizeof(prior)],packed[sizeof(prior)/2];
int main(void) {
    struct grid g={0};
    for(int i=0;i<=10;i++) grid_observe(&g,prior,frame,1000000000LL+17000000LL*i,150000000);
    assert(grid_due(&g,5000000000LL) && g.stable==GRID_COUNT);
    memcpy(g.valid,g.steady,GRID_BYTES);
    g.attempt=g.last;
    for(int i=0;i<32;i++) {
        frame[0]^=255;
        frame[sizeof(frame)-1]^=1;
        grid_observe(&g,prior,frame,g.last+17000000,150000000);
        assert(g.usable==GRID_COUNT-2 && g.stable==g.usable && !grid_due(&g,5000000000LL));
        assert(!grid_has(g.valid,0) && !grid_has(g.valid,GRID_COUNT-1));
    }
    grid_neutral(packed,g.steady);
    assert(packed[0]==128 && packed[1152]==128 && packed[32]==0 && packed[sizeof(packed)-1]==128);
    for(int i=0;i<10;i++) grid_observe(&g,prior,frame,g.last+17000000,150000000);
    assert(grid_due(&g,5000000000LL) && g.stable==GRID_COUNT && g.usable==GRID_COUNT-2);
    static uint8_t wire[SEI_LIMIT],data[DETAIL_LIMIT],dst[DETAIL_LIMIT],mask[GRID_BYTES];
    size_t sz=grid_sei(wire,sizeof(wire),0x80000001,data,sizeof(data),g.valid),n;
    uint32_t gen;
    int partial=0;
    assert(sz && read_grid(wire+4,sz-4,&gen,dst,&n,mask,&partial));
    assert(partial && n==sizeof(data) && !memcmp(dst,data,n) && !memcmp(mask,g.valid,GRID_BYTES));
    assert(!read_detail(wire+4,sz-4,&gen,dst,&n));
    assert(!read_grid(wire+4,sz-5,&gen,dst,&n,mask,&partial));
    grid_observe(&g,prior,frame,g.last+100000001,150000000);
    assert(!g.usable && !g.stable);
    return 0;
}
