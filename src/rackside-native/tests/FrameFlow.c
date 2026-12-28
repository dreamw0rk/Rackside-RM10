// SPDX-License-Identifier: GPL-3.0-or-later
#include "../FrameFlow.h"
#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static uint64_t mark(RNFrameFlow *s,uint32_t frame,uint64_t input,uint64_t receive) {
    uint64_t id=RNFlowReceive(s,frame,input,receive);
    RNFlowDecode(s,id,receive+900);
    RNFlowGPU(s,id,receive+1800);
    return id;
}
static void checkMissingFeedback(unsigned fps,unsigned silentFrames) {
    RNFrameFlow s={0}; RNFlowSummary b={0};
    RNFlowObserve(&s,true,fps);
    uint64_t t=10000000,step=1000000u/fps;
    uint32_t n=1;
    assert(!RNFlowShow(&s,mark(&s,n,t,t),t+8200,&b));
    uint64_t old=0;
    for (unsigned i=1;i<=silentFrames;i++) {
        t+=step;
        uint64_t id=mark(&s,++n,t,t);
        if (!(i%fps)) { old=id; RNFlowSampleEnd(&s,0,fps); }
    }
    assert(old && !RNFlowShow(&s,old,t+8000,&b));
    t+=step;
    assert(!RNFlowShow(&s,mark(&s,++n,t,t),t+8200,&b));
    assert(!b.intervals && !b.count);
    // A short real stall and a long interruption without any received
    // pictures must still be observable, including across empty buckets.
    RNFlowSampleEnd(&s,1,fps);
    t+=157000;
    assert(RNFlowShow(&s,mark(&s,++n,t,t),t+8200,&b));
    assert(b.count==1 && b.longest.input==157000 && b.longest.interval==157000);
    RNFlowSampleEnd(&s,0,0);
    t+=16700000;
    assert(RNFlowShow(&s,mark(&s,++n,t,t),t+8200,&b));
    assert(b.count==2 && b.longest.input==16700000 && b.longest.interval==16700000);
}
static void test(void) {
    checkMissingFeedback(120,2003);
    checkMissingFeedback(120,180);
    checkMissingFeedback(60,1001);
    checkMissingFeedback(60,60);
    puts("No false gap after GPU-only buckets, late callbacks ignored, real 157 ms and 16.7 s input gaps retained");
    RNFrameFlow s={0};
    RNFlowSummary b={0};
    assert(!mark(&s,1,5,1000));
    RNFlowObserve(&s,true,120);
    uint64_t first=mark(&s,UINT32_MAX,1000,10000000);
    assert(!RNFlowShow(&s,first,10005000,&b));
    uint64_t next=mark(&s,0,51000,10050000);
    assert(!RNFlowShow(&s,next,10055000,&b));
    assert(b.intervals==1 && !b.count);
    b=(RNFlowSummary){0}; // flushing a second must preserve the preceding frame
    next=mark(&s,1,112000,10111000);
    assert(RNFlowShow(&s,next,10116000,&b));
    assert(b.intervals==1 && b.count==1 && b.longest.interval==61000);
    assert(b.longest.input==61000 && b.longest.received==61000 && !b.longest.missing);
    assert(b.longest.decoded==61000 && b.longest.afterGPU==3200);
    // An on-time packet and fast GPU cannot explain a late presentation.
    next=mark(&s,2,120333,10119333);
    assert(RNFlowShow(&s,next,10190000,&b));
    assert(b.count==2 && b.longest.interval==74000 && b.longest.input==8333);
    assert(b.longest.afterGPU==68867);
    assert(!RNFlowShow(&s,first,10195000,&b) && !RNFlowShow(&s,next,10195000,&b));
    // Eight unpresented frames, not a packet-gap or a lost frame.
    b=(RNFlowSummary){0};
    for(unsigned i=1;i<=9;i++) next=mark(&s,2+i,120333+i*8300,10119333+i*8300);
    assert(RNFlowShow(&s,next,10252000,&b));
    assert(b.longest.input==8300 && b.longest.received==8300 && !b.longest.missing);
    b=(RNFlowSummary){0};
    next=mark(&s,55,210333,10217000);
    assert(RNFlowShow(&s,next,10310000,&b));
    assert(b.longest.missing==43);
    // Reset on an occluded window or a changed limit. Late completions
    // cannot revive a hidden interval or alter a reused slot.
    RNFlowObserve(&s,false,120);
    assert(!mark(&s,56,217333,10220000));
    RNFlowObserve(&s,true,120);
    assert(!RNFlowShow(&s,next,11000000,&b));
    b=(RNFlowSummary){0};
    assert(!RNFlowShow(&s,mark(&s,57,0,12000000),12003000,&b));
    uint64_t stale=RNFlowReceive(&s,58,0,12100000);
    assert(RNFlowShow(&s,stale,12103000,&b));
    assert(!b.longest.input && !b.longest.decoded && !b.longest.afterGPU);
    for(unsigned i=0;i<RNFlowSlots;i++) next=mark(&s,59+i,220333+8300*i,12110000+8300*i);
    RNFlowGPU(&s,stale,15000123);
    RNFlowDecode(&s,stale,15000123);
    assert(!RNFlowShow(&s,stale,15001000,&b));
    assert(RNFlowShow(&s,next,15003000,&b));
    assert(!b.longest.input && b.longest.afterGPU==15003000-(12110000+8300*255+1800));
    RNFlowObserve(&s,true,15);
    b=(RNFlowSummary){0};
    for(unsigned i=0;i<5;i++) assert(!RNFlowShow(&s,mark(&s,i,1+i*66667,16000000+i*66667),
                                                    16003000+i*66667,&b));
    assert(b.intervals==4 && !b.count);
    RNFlowObserve(&s,true,60);
    assert(!RNFlowShow(&s,mark(&s,6,1,17000000),17003000,&b));
    assert(RNFlowThreshold(20)==100000 && RNFlowThreshold(30)==66667 && RNFlowThreshold(60)==50000);
    puts("Frame flow: threshold, clock origins, rollover, sampling boundary, missing IDs, skipped display, occlusion, ring reuse and 15/20/30/60/120 FPS OK");
}

int main(int argc,char **argv) {
    if (argc==1) {test();return 0;}
    if (argc!=2 || strcmp(argv[1],"--replay")) return 2;
    RNFrameFlow s={0};
    RNFlowObserve(&s,true,120);
    uint32_t n;
    uint64_t t,r,d,g,p;
    int rc;
    while ((rc=scanf("%"SCNu32" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64" %"SCNu64,&n,&t,&r,&d,&g,&p))==6) {
        uint64_t id=RNFlowReceive(&s,n,t,r);
        RNFlowDecode(&s,id,d);
        RNFlowGPU(&s,id,g);
        RNFlowSummary b={0};
        if (!p || !RNFlowShow(&s,id,p,&b)) continue;
        RNFrameGap gap=b.longest;
        printf("%u %"PRIu64" %"PRIu64" %"PRIu64" %"PRIu64" %"PRIu64" %u\n",
            n,gap.interval,gap.input,gap.received,gap.decoded,gap.afterGPU,gap.missing);
    }
    return rc==EOF && s.sequence>0 ? 0 : 1;
}
