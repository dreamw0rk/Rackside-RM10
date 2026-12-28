// SPDX-License-Identifier: GPL-3.0-or-later
// Off-screen integration test, linked with Video.m as it ships. No player or networking.
#import "Video.m"
#include <assert.h>
bool measuring=false,indicator=false;
atomic_bool adaptive=false,stopping;
atomic_uint presented,applied,completed,colored;
void stamp(char phase,unsigned number,uint64_t time,unsigned value) {}
static void test(unsigned rate) {
    CAMetalLayer *layer=[CAMetalLayer layer];
    Video *video=[[Video alloc] initWithLayer:layer policy:RNCatchUp120];
    assert(video);
    [video setWireFPS:rate];
    [video setDisplayFPS:rate];
    [video observePresentation:YES];
    RNPresentationSamples *samples=[video valueForKey:@"samples"];
    assert(samples && samples->flow.visible && samples->flow.rate==rate);
    RNFrameFlow *flow=&samples->flow;
    uint64_t ts=1000000,dt=1000000/rate;
    RNBucket b={0};
    uint64_t id=RNFlowReceive(flow,1,ts,ts);
    RNFlowGPU(flow,id,ts+1000);
    samples->bucket.shown=1;
    assert(!RNFlowShow(flow,id,ts+6000,&samples->bucket.flow));
    [video takeBucket:&b];assert(b.shown==1 && flow->last==id);
    for(unsigned n=2;n<=17*rate+1;n++){
        ts+=dt;
        id=RNFlowReceive(flow,n,ts,ts);
        RNFlowGPU(flow,id,ts+1000);
        RNPush(&samples->bucket.stages[RNGPU],ts,ts+1000);
        if ((n-1)%rate==0) {
            [video takeBucket:&b];
            assert(!b.shown && !b.flow.count && b.stages[RNGPU].count==rate);
            assert(!flow->last && !flow->time);
        }
    }
    assert(!RNFlowShow(flow,id,ts+6200,&samples->bucket.flow));
    ts+=dt;
    id=RNFlowReceive(flow,17*rate+2,ts,ts);
    assert(!RNFlowShow(flow,id,ts+6000,&samples->bucket.flow));
    samples->bucket.shown=1;
    [video takeBucket:&b];
    assert(!b.flow.count && flow->last==id);
    [video takeBucket:&b];
    assert(flow->last==id);
    ts+=16700000;
    id=RNFlowReceive(flow,17*rate+3,ts,ts);
    assert(RNFlowShow(flow,id,ts+6000,&samples->bucket.flow));
    samples->bucket.shown=1;
    [video takeBucket:&b];
    assert(b.flow.count==1 && b.flow.longest.interval==16700000 && b.flow.longest.input==16700000);
    samples->lastPresentedArrival=nowUS();
    assert(video.hasRecentPresentation && video.usesBurstQueue==(rate==120));
    [video suspendDisplay:YES];
    [video observePresentation:NO];
    assert(!video.hasRecentPresentation && !samples->lastPresentedArrival && !RNFlowKnown(flow,id));
    assert(!RNFlowReceive(flow,30,ts,ts));
    [video suspendDisplay:NO];
    [video observePresentation:YES];
    assert(!video.hasRecentPresentation);
    id=RNFlowReceive(flow,31,ts,ts);
    assert(!RNFlowShow(flow,id,ts+5000,&samples->bucket.flow));
    samples->bucket.unconfirmed=rate;
    samples->bucket.gpuDone=rate;
    [video takeBucket:&b];
    assert(!b.shown && !b.stages[RNGPU].count && b.unconfirmed==rate && b.gpuDone==rate);
    assert(!flow->last && !RNFlowKnown(flow,id));
    [video takeBucket:&b];
    assert(!b.unconfirmed && !b.gpuDone);
    puts("No stale presentation after suspend, unconfirmed callbacks and GPU without timestamps OK");
    [video finish];
    printf("Video.takeBucket %u Hz: 17 GPU-only samples, stale callbacks and 16.7 s actual input stall OK\n",rate);
}
int main(void){
    @autoreleasepool{
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        [NSApp finishLaunching];
        test(60);test(120);
    }
}
