// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#import "StreamSettings.h"
#import <QuartzCore/CAMetalLayer.h>
#include <stdatomic.h>
#include <Limelight.h>

extern bool measuring,indicator;
extern atomic_bool adaptive;
extern atomic_bool stopping;
extern atomic_uint presented, applied, completed, colored;
static inline uint64_t nowUS(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000; }
void stamp(char phase, unsigned n, uint64_t t, unsigned value);
void setAdaptive(bool on);
typedef NS_ENUM(NSInteger, RNDisplayPolicy) {
    RNBaseline=3, RNImmediate=4, RNAdaptive=5, RNDisplayLink=6, RNDisplayLinkSync=7, RNSurface=8, RNReserve=9, RNPredict=10
};
@interface Video : NSObject
- (instancetype)initWithLayer:(CAMetalLayer *)layer;
- (instancetype)initWithLayer:(CAMetalLayer *)layer policy:(RNDisplayPolicy)policy;
@property(nonatomic,copy) void (^sizeChanged)(CGSize size);
- (void)setChroma:(RNChroma)mode;
- (void)setDisplayFPS:(unsigned)fps;
- (uint64_t)takeBytes;
- (double)takePresentationMS;
- (int)receive:(PDECODE_UNIT)unit;
- (void)finish;
@end
int play(Video *video, NSDictionary *config, void (^connected)(void), void (^disconnecting)(void));
@interface Screen : NSView
@property (nonatomic) BOOL forwarding;
@property (nonatomic) CGSize videoSize;
- (void)releaseAll;
@end
@interface Control : NSObject
@property(nonatomic,readonly) NSString *problem;
+ (BOOL)valid:(NSString *)ip;
- (instancetype)initWithHost:(NSString *)ip;
- (BOOL)paired;
- (BOOL)check;
@property(nonatomic,readonly) BOOL occupied;
- (BOOL)pair:(NSString *)pin;
- (NSDictionary *)launchMode:(NSString *)mode mbps:(unsigned)rate;
- (void)close;
@end
