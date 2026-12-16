// SPDX-License-Identifier: GPL-3.0-or-later
#include "../DrawableBudget.h"
#include <assert.h>
#include <stdio.h>

static unsigned step(RNDrawableBudget *b,unsigned depth,unsigned delta,unsigned wait,bool pending) {
    return rnDrawableLimit(b,depth,b->previous+delta,wait,pending);
}
static RNDrawableBudget openReserve(void) {
    RNDrawableBudget b={0};
    assert(!step(&b,2,16683,9900,true));
    assert(!step(&b,2,16683,2200,true));
    assert(step(&b,2,16683,2200,true)==3);
    assert(!step(&b,2,16683,2200,true)); // main thread hasn't acknowledged
    return b;
}

int main(void) {
    RNDrawableBudget b={0};
    for(int i=0;i<500;i++){
        assert(!step(&b,2,16683,12000,true));
        assert(!step(&b,2,16683,1999,true));
    }
    for(int i=0;i<200;i++){
        assert(!step(&b,2,3500,8500,true));
        assert(!step(&b,2,29867,8500,true));
    }
    // Frames 305–307 of the slow 0.4 fullscreen replay. Its A...L
    // timestamps also include selecting the most recent decoded surface.
    b=(RNDrawableBudget){0};
    assert(!step(&b,2,16370,27,false));
    assert(!step(&b,2,15520,7723,true));
    assert(step(&b,2,13689,10668,true)==3);
    b=openReserve();
    for(int i=1;i<=4;i++) assert(step(&b,3,16683,28,false)==(i==4 ? 2:0));
    for(int i=0;i<4;i++) assert(!step(&b,3,16683,9999,true));
    assert(b.cooldown==12);
    b=openReserve();
    for(int i=1;i<=4;i++) assert(step(&b,3,16683,28,true)==(i==4 ? 2:0));
    assert(b.cooldown==60);
    for(int i=0;i<61;i++) assert(!step(&b,2,16683,6000,true));
    assert(step(&b,2,16683,6000,true)==3);
    b=openReserve();
    for(int i=1;i<=12;i++) assert(step(&b,3,16683,28,i%2)==(i==12 ? 2:0));
    b=openReserve();
    assert(step(&b,3,100000,1000,true)==2);
    b=openReserve();
    assert(step(&b,3,3500,1000,true)==2);
    puts("drawable budget: isolated stalls, burst pairs, async acknowledgement, cooldown, recovery, timeout OK");
}
