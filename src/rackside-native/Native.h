// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <TargetConditionals.h>
#if TARGET_OS_IOS
#import <UIKit/UIKit.h>
#else
#import <Cocoa/Cocoa.h>
#include "Pointer.h"
#include "PointerTime.h"
#include "KeyboardTools.h"
@class Screen;
#endif
#include "SessionPolicy.h"
#import "StreamSettings.h"
#import "Upscale.h"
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
    RNBaseline=3, RNImmediate=4, RNAdaptive=5, RNDisplayLink=6, RNDisplayLinkSync=7, RNSurface=8, RNReserve=9, RNPredict=10, RNStable60=11, RNCatchUp120=12
};
@interface Video : NSObject
- (instancetype)initWithLayer:(CAMetalLayer *)layer;
- (instancetype)initWithLayer:(CAMetalLayer *)layer policy:(RNDisplayPolicy)policy;
@property(nonatomic,copy) void (^sizeChanged)(CGSize size);
- (void)setImageFlags:(unsigned)flags;
- (BOOL)spatialActive;
#if TARGET_OS_IOS
+ (void)checkSpatial:(void (^)(BOOL))completion;
- (void)refreshDisplayHz:(NSInteger)maxFPS;
- (void)takeMobileFrames:(unsigned *)frames gaps:(unsigned *)gaps bytes:(uint64_t *)bytes;
// Invoked on main only after the new GPU configuration completed a frame.
@property(nonatomic,copy) void (^outputChanged)(CGSize input,CGSize output,BOOL spatial);
#endif
- (void)setChroma:(RNChroma)mode;
- (void)setDisplayFPS:(unsigned)fps;
- (void)setWireFPS:(unsigned)fps;
#if !TARGET_OS_IOS && defined(PRIZMA_RGB_SOAK)
// Configure before the first frame of a lab session.
- (void)setHDPresentation:(unsigned)mode;
#endif
- (uint64_t)takeBytes;
- (double)takePresentationMS;
- (void)takeBucket:(RNBucket *)bucket;
#if !TARGET_OS_IOS
@property(atomic,weak) Screen *pointerScreen;
- (void)setLoupePoint:(CGPoint)uv displayedSize:(CGSize)size;
- (BOOL)hasLoupe;
- (void)requestTextFrame:(void (^)(CVPixelBufferRef))handler;
- (void)requestAgentFrame:(void (^)(CVPixelBufferRef))handler;
- (BOOL)hasRecentPresentation;
- (void)noteInteractiveMotion;
- (void)observePresentation:(BOOL)visible;
- (BOOL)usesBurstQueue;
- (void)suspendDisplay:(BOOL)suspended;
- (void)onFirstPresentation:(dispatch_block_t)ready;
- (unsigned)stallThresholdMS;
- (void)refreshDisplay:(NSScreen *)screen;
#endif
- (int)receive:(PDECODE_UNIT)unit;
- (void)finish;
@end
int play(Video *video, NSDictionary *config, void (^connected)(void), void (^disconnecting)(void));
#if TARGET_OS_IOS
void RNResumeAudioOutput(void);
#endif
#if !TARGET_OS_IOS
BOOL PZRTSPTimeout(void);
void PZSetAudioMuted(BOOL muted);
BOOL PZAudioActive(void);
@interface Screen : NSView
@property (nonatomic) BOOL forwarding;
@property (nonatomic) BOOL agentHasPointer;
@property (nonatomic) BOOL localCursor;
@property (nonatomic) BOOL measurePointer;
@property (nonatomic) BOOL fastPointer;
- (void)cursorProbe:(RNArrowLocation)location kind:(RNPointerKind)kind local:(BOOL)local tracking:(BOOL)tracking
             epoch:(uint64_t)epoch arrival:(uint64_t)arrival;
- (RNMotionReading)motionReading;
- (void)recordTrip:(RNPointerTrip)trip epoch:(uint64_t)epoch;
- (unsigned)pointerTargets:(RNPoint *)out size:(CGSize)size epoch:(uint64_t *)epoch
                   arrival:(uint64_t)arrival timing:(RNPointerBatch *)timing;
@property (nonatomic) NSRect cursorExclusion;
@property (nonatomic) BOOL macShortcuts;
@property (nonatomic) BOOL followLanguage;
@property (nonatomic) RNLayoutSwitch layoutShortcut;
- (BOOL)sendShortcut:(RNChord)chord;
@property (nonatomic) BOOL invertScroll;
@property (nonatomic) BOOL noMomentum;
@property (nonatomic) NSInteger scrollPercent;
- (BOOL)active;
- (BOOL)inputIdle;
@property(nonatomic,copy) NSArray *shortcutRows;
@property(nonatomic,copy) void (^requestTyping)(void);
@property(nonatomic,copy) void (^requestQuickPaste)(void);
@property(nonatomic,copy) void (^requestLanguage)(void);
@property(nonatomic,copy) void (^requestCopyText)(void);
@property(nonatomic,copy) void (^layoutUncertain)(void);
@property(nonatomic,copy) void (^interactiveMotion)(void);
- (void)showBriefStatus:(NSString *)message;
@property(nonatomic,readonly,getter=isTyping) BOOL typing;
- (BOOL)startTyping:(RNTypingPlan *)plan rate:(NSInteger)rate;
- (void)cancelTyping;
- (BOOL)sendChord:(RNChord)chord;
- (BOOL)remoteCommand:(RNRemoteCommand)action;
@property (nonatomic) CGSize videoSize;
- (void)releaseAll;
- (void)syncMouseCoalescing;
- (unsigned)pointerTargets:(RNPoint *)out size:(CGSize)size epoch:(uint64_t *)epoch;
@end
#endif
@interface Control : NSObject
@property(nonatomic,readonly) NSString *problem;
+ (BOOL)valid:(NSString *)ip;
- (instancetype)initWithHost:(NSString *)ip;
#if !TARGET_OS_IOS
- (instancetype)initWithHost:(NSString *)ip identityDirectory:(NSString *)directory;
// Foreground Mac setup only. Never retry a state-changing request.
@property (nonatomic,copy) void (^startupMessage)(NSString *,BOOL canCancel);
- (void)cancelStartup;
#endif
- (BOOL)paired;
- (BOOL)check;
@property(nonatomic,readonly) BOOL occupied;
@property(nonatomic) BOOL wantsAudio;
@property(nonatomic) BOOL wantsDetail422;
@property(nonatomic,readonly) BOOL transientFailure;
- (BOOL)pair:(NSString *)pin;
- (NSDictionary *)launchMode:(NSString *)mode mbps:(unsigned)rate;
- (NSDictionary *)launchMode:(NSString *)mode mbps:(unsigned)rate fps:(unsigned)fps;
- (NSDictionary *)rateWithNonce:(uint64_t)nonce kbps:(unsigned)target level:(unsigned)level
    rtt:(int)rtt jitter:(unsigned)jitter gaps:(unsigned)gaps frames:(unsigned)frames
    httpStatus:(NSInteger *)outStatus;
- (NSDictionary *)boardRequest:(NSString *)action httpStatus:(NSInteger *)outStatus
    errorText:(NSString **)outError;
- (void)close;
@end
