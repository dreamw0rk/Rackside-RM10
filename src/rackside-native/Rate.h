// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#include "RTPHealth.h"

enum { RNFull=0, RNBaseOnly=1, RNRescue=2 };
typedef struct { uint64_t nonce; uint32_t current, ceiling, version, level; } RNRateReply;
typedef struct { unsigned floorRTT,bad,good,wait,empty,backoff,probe; } RNLink;
typedef struct { unsigned kbps,level; } RNRatePlan;

// A second without a complete frame used to skip adaptation altogether.
// A fully silent socket can also be sleep/disconnect: require two ticks.
// Don't treat quiet control RTT as recovery without successful video.
static inline RNRatePlan RNPlan(RNLink *l,RNRateReply ack,int rtt,unsigned jitter,
                               unsigned gaps,unsigned frames,RNTraffic video) {
    unsigned cap=ack.ceiling, now=ack.current, level=ack.level;
    BOOL extended=ack.version==2;
    if (rtt>=0 && (!l->floorRTT || (unsigned)rtt+1<l->floorRTT)) l->floorRTT=rtt+1;
    int extra=rtt+1-(int)l->floorRTT;
    l->empty=frames ? 0 : MIN(l->empty+1,3u);
    // A bounded difference tolerates timer skew and frames in flight.
    BOOL blocked=(!frames && video.packets) || l->empty>=2 ||
        (video.frames>=10 && frames*4<video.frames);
    BOOL heavy=gaps>=8 || (video.frames>=12 && video.frames>frames+8);
    BOOL bad=heavy || gaps>=2 || (rtt>=0 && (extra>=25 || jitter>=15));
    BOOL clean=frames && !gaps && video.frames<=frames+3 && rtt>=0 && extra<10 && jitter<7;
    l->bad=bad ? MIN(4u,l->bad+1) : 0;
    l->good=clean ? MIN(60u,l->good+1) : 0;
    if (l->probe) l->probe--;
    if (l->wait && !blocked) { l->wait--; return (RNRatePlan){now,level}; }
    if (blocked || heavy || l->bad>=3) {
        if (l->probe) { l->backoff=MIN(3u,l->backoff+1); l->probe=0; }
        if (blocked) {
            now=extended ? 1000 : 10000;
            level=extended ? RNRescue : RNFull;
        } else if (level!=RNRescue) {
            level=extended ? RNBaseOnly : RNFull;
            unsigned floor=extended ? 4000 : 10000;
            now=MAX(floor,heavy ? MIN(now/2,10000u) : now*2/3);
        }
    } else if (l->good>=(level ? (4u<<l->backoff) : 3u)) {
        if (level==RNRescue) { level=RNBaseOnly; now=MIN(cap,4000u); }
        else {
            if (now>=MIN(cap,10000u)) level=RNFull;
            now=MIN(cap,now+10000u);
        }
        if (level!=ack.level) l->probe=5;
        if (!level && now==cap && !l->probe) l->backoff=0;
    }
    now=MIN(now,cap);
    if (now!=ack.current || level!=ack.level) {
        l->good=l->bad=0;
        l->wait=1;
    }
    return (RNRatePlan){now,level};
}
typedef RNRateReply (^RNRateTransport)(uint64_t nonce,unsigned target,unsigned version,unsigned level,
    int rtt,unsigned jitter,unsigned gaps,unsigned frames,BOOL *fallbackSSH);
RNRateReply RNRateReplyFromJSON(NSDictionary *dict,uint64_t expectedNonce,
    unsigned expectedTarget,unsigned expectedLevel);
#if !TARGET_OS_IOS
RNRateReply RNRateExchange(NSString *ip,uint64_t nonce,unsigned target);
#endif
@interface RNRate : NSObject
// User-selected display preset. Zero keeps the negotiated ceiling.
@property(nonatomic) unsigned presetKbps;
@property(nonatomic,readonly) unsigned ceiling;
@property(nonatomic,readonly) BOOL unavailable;
@property(nonatomic,readonly) BOOL inband;
@property(nonatomic,readonly) unsigned target,level,version;
@property(nonatomic,readonly) NSString *status;
- (instancetype)initWithIP:(NSString *)host;
- (instancetype)initWithIP:(NSString *)host transport:(RNRateTransport)transport;
- (void)sample:(BOOL)enabled rtt:(int)rtt variation:(unsigned)v gaps:(unsigned)gaps
        frames:(unsigned)frames traffic:(RNTraffic)traffic;
@end
