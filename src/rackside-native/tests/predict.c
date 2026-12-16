// SPDX-License-Identifier: GPL-3.0-or-later
#include "../PresentPredictor.h"
#include <assert.h>
#include <stdio.h>

static RNPresentHistory train(unsigned interval, unsigned service) {
    RNPresentHistory h={0};
    for (unsigned i=0;i<3;++i) {
        uint64_t shown=1000000+i*interval;
        RNPresentPlan p=rnPlanPresent(&h,shown-service);
        assert(!p.forecast && !p.call);
        rnPresented(&h,p,shown);
    }
    return h;
}

int main(void) {
    for (unsigned interval=8333; interval<=16667; interval+=4167) {
        RNPresentHistory h=train(interval,2700);
        RNPresentPlan p=rnPlanPresent(&h,h.last+interval-2700);
        assert(p.forecast==h.last+interval && p.previous==h.last);
        assert(!p.rescue && p.call==p.forecast-2362 && p.call-p.now<=650);
        rnPresented(&h,p,p.forecast);
        p=rnPlanPresent(&h,h.last+interval-1200);
        assert(!p.call && p.forecast);
        rnPresented(&h,p,p.forecast+2200);
        assert(!rnPlanPresent(&h,h.last+interval-2700).forecast);
    }
    RNPresentHistory h=train(16667,16200);
    RNPresentPlan p=rnPlanPresent(&h,h.last+400);
    assert(p.forecast==h.last+16667 && p.rescue && p.call==h.last+2433);
    rnPresented(&h,p,p.forecast);
    for (int i=0;i<8;++i) {
        p=rnPlanPresent(&h,h.last+400);
        assert(p.forecast && !p.call);
        rnPresented(&h,p,p.forecast);
    }
    assert(rnPlanPresent(&h,h.last+400).rescue);
    h=train(16667,2700);
    uint64_t old=h.last;
    RNPresentPlan x=rnPlanPresent(&h,old+14000),y=rnPlanPresent(&h,old+14100);
    assert(x.call && !y.forecast && !y.call);
    rnPresented(&h,y,old+16800);
    rnPresented(&h,x,old+16667);
    assert(h.last==old+16800 && !h.consistent);
    p=rnPlanPresent(&h,h.last+13000);
    rnPresented(&h,p,0);
    assert(!h.last && !h.period && h.cooldown);
    h=train(16667,2700);
    assert(!rnPlanPresent(&h,h.last+75000).forecast);
    h=train(16667,2700);
    assert(!rnPlanPresent(&h,h.last-1).call);
    for (unsigned age=0;age<25000;age+=7) {
        for (unsigned cost=1500;cost<=18000;cost+=157) {
            h=train(16667,cost);
            p=rnPlanPresent(&h,h.last+age);
            if (p.call) {
                assert(p.previous && p.previous<=p.now && p.now+100<p.call);
                assert(p.call<p.forecast && p.call-p.now<=(p.rescue?2200:650));
            }
        }
    }
    puts("Presentation forecast, feedback ordering, bounded deadlines and backoff OK");
}
