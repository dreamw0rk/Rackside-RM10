// SPDX-License-Identifier: GPL-3.0-or-later
#define RN_RTP_IMPL
#import "Rate.h"
#include <assert.h>
#include <unistd.h>
#include <time.h>

static void policy(void) {
    rnResetTraffic();
    rnReceiveRTP(UINT32_MAX,100);
    rnReceiveRTP(0,101);
    rnReceiveRTP(UINT32_MAX,102);
    rnReceiveRTP(0,103);
    RNTraffic stats=RNTakeTraffic();
    assert(stats.frames==2 && stats.packets==4 && stats.bytes==406);
    assert(!RNTakeTraffic().packets);
    RNLink l={0};
    RNRateReply a={1,60000,60000,2,0};
    RNTraffic ok={240,240000,60};
    RNRatePlan r={0};
    for(int i=0;i<60;i++)
        assert(RNPlan(&l,a,83,2,0,60,ok).kbps==60000);
    for(int i=0;i<3;i++) r=RNPlan(&l,a,115,3,0,60,ok);
    assert(r.kbps==40000 && r.level==RNBaseOnly);
    a.current=r.kbps; a.level=r.level;
    r=RNPlan(&l,a,83,2,0,0,ok);
    assert(r.kbps==1000 && r.level==RNRescue);
    a.current=r.kbps; a.level=r.level;
    for(int i=0;i<30;i++) assert(RNPlan(&l,a,83,2,0,0,ok).level==RNRescue);
    unsigned steps=0;
    for(int i=0;i<50;i++) {
        r=RNPlan(&l,a,83,2,0,60,ok);
        assert(r.kbps>=a.current && r.kbps<=a.ceiling);
        if(r.kbps>a.current) steps++;
        a.current=r.kbps; a.level=r.level;
    }
    assert(a.current==60000 && a.level==RNFull && steps>=6);
    l=(RNLink){0};
    assert(RNPlan(&l,a,4,0,0,0,(RNTraffic){0}).kbps==60000);
    assert(RNPlan(&l,a,4,0,0,0,(RNTraffic){0}).level==RNRescue);
    a.version=1;
    r=RNPlan(&l,a,4,0,0,0,ok);
    assert(r.kbps==10000 && !r.level);
    a=(RNRateReply){1,10000,10000,2,0};
    l=(RNLink){0};
    r=RNPlan(&l,a,4,0,20,32,ok);
    assert(r.kbps==5000 && r.level==RNBaseOnly);
    a.current=r.kbps; a.level=r.level;
    for(int i=0;i<60;i++) {
        r=RNPlan(&l,a,-1,0,0,60,ok);
        assert(r.kbps==5000 && r.level==RNBaseOnly);
    }
    for(int i=0;i<20;i++) {
        r=RNPlan(&l,a,4,0,0,60,ok);
        assert(r.kbps<=10000);
        a.current=r.kbps; a.level=r.level;
    }
    assert(r.kbps==10000 && !r.level);
    assert(!RNRateExchange(@"bad address",0,0).nonce);
    assert(!RNRateExchange(@"127.0.0.1",1,9000).nonce);
    // In-band JSON parsing preserves full 64-bit nonces and enforces bounds.
    NSDictionary *good=@{@"v":@2,@"gen":@"18446744073709551615",@"current":@25000,@"ceiling":@60000,@"level":@1};
    RNRateReply parsed=RNRateReplyFromJSON(good,UINT64_MAX,25000,1);
    assert(parsed.nonce==UINT64_MAX && parsed.current==25000 && parsed.ceiling==60000 && parsed.version==2 && parsed.level==1);
    assert(!RNRateReplyFromJSON(good,UINT64_MAX-1,25000,1).nonce);
    assert(!RNRateReplyFromJSON(@{@"v":@2,@"gen":@"0",@"current":@25000,@"ceiling":@60000,@"level":@0},0,0,0).nonce);
    assert(!RNRateReplyFromJSON(@{@"v":@2,@"gen":@"42",@"current":@900,@"ceiling":@60000,@"level":@2},0,0,0).nonce);
    assert(!RNRateReplyFromJSON(@{@"v":@2,@"gen":@"42",@"current":@9000,@"ceiling":@60000,@"level":@0},0,0,0).nonce);
    assert(RNRateReplyFromJSON(@{@"v":@2,@"gen":@"42",@"current":@5000,@"ceiling":@8000,@"level":@0},0,0,0).current==5000);
    // Custom in-band transport drives RNRate without touching SSH.
    __block unsigned calls=0;
    RNRate *ib=[[RNRate alloc] initWithIP:@"192.168.1.10" transport:^RNRateReply(uint64_t nonce,unsigned target,unsigned version,unsigned level,int rtt,unsigned jitter,unsigned gaps,unsigned frames,BOOL *fallbackSSH){
        calls++;
        (void)version; (void)rtt; (void)jitter; (void)gaps; (void)frames;
        if (fallbackSSH) *fallbackSSH=NO;
        return nonce ? (RNRateReply){nonce,target,60000,2,level} : (RNRateReply){99,60000,60000,2,0};
    }];
    [ib sample:YES rtt:5 variation:1 gaps:0 frames:60 traffic:ok];
    CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.2,false);
    assert(calls==1 && ib.inband && ib.target==60000);
    for (NSNumber *preset in @[@30000,@10000,@60000]) {
        ib.presetKbps=preset.unsignedIntValue;
        [ib sample:NO rtt:4 variation:0 gaps:0 frames:60 traffic:ok];
        CFRunLoopRunInMode(kCFRunLoopDefaultMode,.1,false);
        assert(ib.target==preset.unsignedIntValue && ib.ceiling==60000);
    }
    ib.presetKbps=10000;
    [ib sample:YES rtt:4 variation:0 gaps:0 frames:60 traffic:ok];
    CFRunLoopRunInMode(kCFRunLoopDefaultMode,.1,false);
    for (int i=0;i<10;i++) [ib sample:YES rtt:4 variation:0 gaps:0 frames:60 traffic:ok];
    assert(ib.target<=10000 && ib.ceiling==60000);
    RNRate *low=[[RNRate alloc] initWithIP:@"fixture" transport:^RNRateReply(uint64_t n,unsigned rate,unsigned ver,unsigned lvl,int r,unsigned j,unsigned g,unsigned f,BOOL *fallback){
        assert(!n || rate<=30000);
        return (RNRateReply){7,30000,30000,2,0};
    }];
    low.presetKbps=60000;
    for (int i=0;i<2;i++) {
        [low sample:NO rtt:4 variation:0 gaps:0 frames:60 traffic:ok];
        CFRunLoopRunInMode(kCFRunLoopDefaultMode,.1,false);
    }
    assert(low.target==30000 && low.ceiling==30000);
    puts("Live manual presets 30/10/60, adaptive limit and negotiated ceiling OK");
    puts("Rate ceiling, loss, RTT floor, jitter, recovery, disabled transport, in-band JSON OK");
}
int main(int argc,char **argv) {
    @autoreleasepool {
        policy();
        if (argc==1) return 0;
        if (argc!=3 || strcmp(argv[1],"--live")) return 2;
        NSString *ip=@(argv[2]);
        RNRateReply state={0};
        for (int i=0;i<6 && !state.nonce;i++) { sleep(1); state=RNRateExchange(ip,0,0); }
        if (!state.nonce || state.ceiling!=60000 || state.current!=60000) return 3;
        // Authorized, single test session only. Never reacquire a new generation.
        for (NSNumber *value in @[@60000,@50000,@30000,@15000,@45000,@60000]) {
            unsigned r=value.unsignedIntValue;
            RNRateReply ack=RNRateExchange(ip,state.nonce,r);
            printf("%llu %u %u\n",clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000,r,ack.current); fflush(stdout);
            if (ack.nonce!=state.nonce || ack.current!=r) return 4;
            sleep(2);
        }
        if (RNRateExchange(ip,state.nonce^1,15000).nonce) return 5;
        if (RNRateExchange(ip,0,0).current!=60000) return 6;
    }
    return 0;
}
