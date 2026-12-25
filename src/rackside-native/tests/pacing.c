// SPDX-License-Identifier: GPL-3.0-or-later
#include "../FramePacer.h"
#include <assert.h>
#include <stdio.h>

static unsigned step(FramePacer *s,unsigned n,unsigned gap,unsigned age,bool busy) {
    uint64_t t=s->lastArrival+gap;
    return decidePace(s,n,t,t+age,busy?0:s->lastArrival);
}
int main(void) {
    FramePacer s={0};
    assert(step(&s,1,RNFrameUS,2100,false)==RNRestart);
    for (unsigned n=2;n<=500;n++) {
        unsigned f=step(&s,n,RNFrameUS+(n%2?50:-50),2100,false);
        assert(f==0 && s.jitter<250);
    }
    // No intervention for an outstanding picture on a steady feed.
    assert(step(&s,501,RNFrameUS,2100,true)==RNOutstanding);
    assert((step(&s,502,8500,2100,true)&(RNEarly|RNOutstanding|RNAfterGPU))==
           (RNEarly|RNOutstanding|RNAfterGPU));
    assert(step(&s,503,RNFrameUS,2100,false)==(RNRecovery|RNAfterGPU));
    assert(step(&s,504,RNFrameUS,2100,false)==0);
    assert(step(&s,505,RNFrameUS-1500,2100,false)==0);
    assert(step(&s,506,RNFrameUS,2100,false)==0);
    assert(step(&s,507,15500,5300,true)&RNUrgent);
    assert(!(step(&s,508,9000,5000,true)&RNAfterGPU));
    assert(!(step(&s,509,33500,1100,true)&RNAfterGPU));
    assert(step(&s,511,RNFrameUS,1100,false)==RNRestart);
    assert(s.jitter==0 && s.recovery==0);
    assert(step(&s,512,1000000,2100,false)==RNRestart);
    assert(step(&s,513,0,2100,true)==RNRestart);
    assert(step(&s,UINT32_MAX,16000,2100,true)==RNRestart);
    assert(step(&s,0,RNFrameUS,1800,false)==0);
    uint64_t t=s.lastArrival;
    assert(decidePace(&s,1,t-1,t,0)==RNRestart);
    assert(decidePace(&s,2,t+1,t,t)==RNRestart);
    FramePacer stalled={0};
    assert(step(&stalled,1,RNFrameUS,2000,false)==RNRestart);
    assert(step(&stalled,2,8400,2000,false)&RNAfterGPU);
    for (unsigned i=3;i<103;++i) {
        unsigned plan=step(&stalled,i,RNFrameUS,2000,true);
        assert((plan&RNBackoff) && !(plan&RNAfterGPU));
    }
    for (unsigned i=103;i<115;++i)
        assert(step(&stalled,i,RNFrameUS,2000,false)==RNBackoff);
    for (unsigned i=115;i<118;++i)
        assert(step(&stalled,i,8000,2000,false)&RNAfterGPU);
    assert(step(&stalled,118,8000,2000,false)&RNBackoff);
    assert(step(&stalled,122,RNFrameUS,2000,false)==RNRestart);
    assert(!stalled.backoff && !stalled.deferred);
    for (unsigned n=3;n<50003;++n) {
        unsigned gap=(n*2654435761u)%90000+1,age=(n*2903u)%9500;
        unsigned f=step(&s,n,gap,age,n%2);
        assert(s.jitter<=8000 && s.recovery<=1 && s.deferred<=3 && s.backoff<=12);
        assert(!(f&RNAfterGPU) || (gap<=20683 && age<5000 && !(f&(RNUrgent|RNRestart))));
    }
    {
        FramePacer p120={.frameUS=8333};
        assert(step(&p120,1,8333,1200,false)==RNRestart);
        for (unsigned n=2;n<=500;n++) {
            unsigned f=step(&p120,n,8333+(n%2?40:-40),1200,false);
            assert(f==0 && p120.jitter<200);
        }
        assert(step(&p120,501,8333,1200,true)==RNOutstanding);
        assert((step(&p120,502,4000,1200,true)&(RNEarly|RNOutstanding|RNAfterGPU))==
               (RNEarly|RNOutstanding|RNAfterGPU));
    }
    puts("pacing: steady, burst, recovery, slow decode, pause, wrap, sustained backpressure, 120Hz and 50000 varied timings OK");
}
