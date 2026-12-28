// SPDX-License-Identifier: GPL-3.0-or-later
#include "../HDFrameClock.h"
#include <assert.h>
#include <stdio.h>
static unsigned baseline(RNHDFrameClock *c,uint32_t n,uint64_t a,uint64_t b) {
    return rnHDLead(c,n,a,b,10500);
}
int main(void) {
    RNHDFrameClock c={0};
    uint64_t t=1000000;
    assert(baseline(&c,1,t,t+2000)==8500);
    assert(baseline(&c,2,t+16667,t+18667)==8500);
    // The third frame arrives almost two periods late. Catch up
    // without adding latency, then recover the pre-burst phase.
    assert(!baseline(&c,3,t+65000,t+67000));
    assert(!baseline(&c,4,t+65500,t+67500));
    unsigned lead=baseline(&c,5,t+66668,t+68668);
    assert(lead>=8500 && lead<=8800);
    assert(baseline(&c,9,t+80000,t+81000)==9500);
    assert(!baseline(&c,10,t+90000,t+105000));
    assert(!baseline(&c,11,t+95000,t+94000) && !c.arrival);
    assert(baseline(&c,UINT32_MAX,t,t)==10500);
    assert(baseline(&c,0,t+16667,t+16667)==10500);
    for(unsigned i=1;i<36001;i++) {
        t+=16667;
        uint64_t a=t+(i%101==0?33000:i%1000);
        unsigned elapsed=(i*7919u)%22000;
        unsigned us=baseline(&c,i,a,a+elapsed);
        assert(!us || us+elapsed<=12500);
    }
    assert(!rnHDLead(&c,1,t,t,20000));
    assert(rnHDLead(&c,2,t,t+2000,4500)==2500);
    assert(!rnHDLead(&c,3,t+16667,t+21667,4500));
    puts("PASS 60 Hz deadlines: drift, burst, late GPU, gap and wrap");
}
