// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

// Exactly the EDIDs provided by rc2/control.py and the matching Moonlight
// server modes. The server currently rejects any other transport cadence.
enum { RNWireFPS=60 };
static inline NSArray<NSString *> *RNResolutions(void) {
    return @[@"2304x1440",@"1920x1200",@"2560x1440",@"1920x1080"];
}
static inline CGSize RNSize(NSString *token) {
    if ([token isEqual:@"1920x1080"]) return CGSizeMake(1920,1080);
    if ([token isEqual:@"1920x1200"]) return CGSizeMake(1920,1200);
    if ([token isEqual:@"2560x1440"]) return CGSizeMake(2560,1440);
    return CGSizeMake(2304,1440);
}
static inline BOOL RNKnownSize(int w,int h) {
    return (w==1920 && (h==1080 || h==1200)) || ((w==2304 || w==2560) && h==1440);
}
static inline BOOL RNCanColor(CGSize size) {
    return size.width==2304 && size.height==1440;
}
typedef NS_ENUM(NSInteger, RNChroma) {
    RNChromaAuto=0, RNBase=420, RNAdaptive422=422, RNAdaptive444=444, RNWide444=445
};
static inline RNChroma RNChromaPref(NSInteger value) {
    return value==420 || value==422 || value==444 || value==445 ? (RNChroma)value : RNChromaAuto;
}
static inline BOOL RNRGB(RNChroma mode) {
    return mode==RNAdaptive444 || mode==RNWide444;
}
static inline RNChroma RNChromaForSize(CGSize size, RNChroma mode) {
    if (mode==RNWide444 && RNCanColor(size)) return RNWide444;
    if ((mode==RNChromaAuto || mode==RNAdaptive422) && RNCanColor(size)) return RNAdaptive422;
    if ((mode==RNChromaAuto || mode==RNAdaptive444) && size.width==1920 && size.height==1080) return RNAdaptive444;
    return RNBase;
}
static inline NSString *RNSizeTitle(CGSize size) {
    return [NSString stringWithFormat:@"%d × %d",(int)size.width,(int)size.height];
}
static inline NSString *RNResolution(id token) {
    return [token isKindOfClass:NSString.class] && [RNResolutions() containsObject:token] ? token : @"auto";
}
static inline unsigned RNMbps(NSInteger mbps) {
    return mbps>=10 && mbps<=60 && mbps%10==0 ? (unsigned)mbps : 60;
}
static inline unsigned RNDisplayFPS(NSInteger fps) {
    return fps==15 || fps==20 || fps==30 ? (unsigned)fps : 60;
}
// Decide before asynchronous decode so callback order cannot change the
// cadence. Decode reference pictures and advance the 4:2:2 history even
// when they won't be drawn. No waits, no extra buffering.
typedef struct { unsigned last, stride; } RNDisplayGate;
static inline bool RNShouldRender(RNDisplayGate *gate,unsigned fps,unsigned number) {
    unsigned stride=RNWireFPS/RNDisplayFPS(fps);
    if (stride!=gate->stride || number-gate->last>=stride || stride==1) {
        gate->last=number;
        gate->stride=stride;
        return true;
    }
    return false;
}
