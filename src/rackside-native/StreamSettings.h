// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include <arpa/inet.h>
#include <string.h>

// Keep the saved destination list and the transport on the same LAN policy.
static inline BOOL RNLocalIPv4(NSString *ip) {
    struct in_addr addr;
    if (![ip isKindOfClass:NSString.class] || !ip.length || ip.length>15) return NO;
    const char *text=ip.UTF8String;
    if (!text || strlen(text)!=ip.length || inet_pton(AF_INET,text,&addr)!=1) return NO;
    uint32_t h=ntohl(addr.s_addr);
    return h>>24==10 || h>>20==0xac1 || h>>16==0xc0a8;
}

// Exactly the EDIDs provided by rc2/control.py and the matching Moonlight
// server modes. The server currently rejects any other transport cadence.
enum { RNWireFPS=60 };
static inline NSArray<NSString *> *RNResolutions(void) {
    return @[@"2304x1440",@"1920x1200",@"2560x1440",@"1920x1080",@"3440x1440"];
}
static inline CGSize RNSize(NSString *token) {
    if ([token isEqual:@"1920x1080"]) return CGSizeMake(1920,1080);
    if ([token isEqual:@"1920x1200"]) return CGSizeMake(1920,1200);
    if ([token isEqual:@"2560x1440"]) return CGSizeMake(2560,1440);
    if ([token isEqual:@"3440x1440"]) return CGSizeMake(3440,1440);
    return CGSizeMake(2304,1440);
}
static inline BOOL RNKnownSize(int w,int h) {
    return (w==1920 && (h==1080 || h==1200)) || ((w==2304 || w==2560 || w==3440) && h==1440);
}
// Choose by usable aspect ratio first, then nearest supported pixel size.
// A portrait screen has no matching profile. Keep the current signal.
static inline NSString *RNMatchDisplay(CGSize pixels) {
    if (!(pixels.width>pixels.height && pixels.height>0)) return @"auto";
    CGFloat aspect=pixels.width/pixels.height;
    if (aspect>=2.1 && pixels.width>=3200) return @"3440x1440";
    if (aspect<1.69) return pixels.width>=2112 ? @"2304x1440" : @"1920x1200";
    return pixels.width>=2240 ? @"2560x1440" : @"1920x1080";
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
    if ((mode==RNChromaAuto || mode==RNAdaptive422) && RNKnownSize((int)size.width,(int)size.height)) return RNAdaptive422;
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
    if (mbps==25 || mbps==80 || mbps==100 || mbps==120 || mbps==150) return (unsigned)mbps;
    return mbps>=10 && mbps<=60 && mbps%10==0 ? (unsigned)mbps : 60;
}
static inline unsigned RNDisplayFPS(NSInteger fps) {
    if (fps==120) return 120;
    return fps==15 || fps==20 || fps==30 ? (unsigned)fps : 60;
}
static inline unsigned RNWireFPSFor(CGSize size, unsigned fps) {
    return fps==120 && (int)size.width==1920 && (int)size.height==1080 ? 120 : RNWireFPS;
}
static inline bool RNSupportedWireRate(int w, int h, int rate) {
    return rate==RNWireFPS || (rate==120 && w==1920 && h==1080);
}
// Decide before asynchronous decode so callback order cannot change the
// cadence. Decode reference pictures and advance the 4:2:2 history even
// when they won't be drawn. No waits, no extra buffering.
typedef struct { unsigned last, stride, phase, limit; } RNDisplayGate;
// The ultra-wide HDMI signal is 40 Hz even when the transport requests 60.
// Preserve the fractional cadence for 30 and 15 FPS local display limits.
static inline bool RNRenderUltra(RNDisplayGate *gate,unsigned fps,unsigned number) {
    unsigned limit=RNDisplayFPS(fps);
    unsigned delta=number-gate->last;
    gate->last=number;
    gate->stride=0;
    if (gate->limit!=limit || delta>40) {
        gate->limit=limit;
        gate->phase=0;
        return true;
    }
    if (limit>=40) return true;
    gate->phase+=delta*limit;
    if (gate->phase<40) return false;
    gate->phase%=40;
    return true;
}
static inline bool RNShouldRenderWire(RNDisplayGate *gate,unsigned wireFPS,unsigned fps,unsigned number) {
    gate->limit=0;
    unsigned limit=RNDisplayFPS(fps);
    unsigned source=wireFPS>=RNWireFPS ? wireFPS : RNWireFPS;
    unsigned stride=limit>=source ? 1u : source/limit;
    if (!stride) stride=1u;
    if (stride!=gate->stride || number-gate->last>=stride || stride==1) {
        gate->last=number;
        gate->stride=stride;
        return true;
    }
    return false;
}
static inline bool RNShouldRender(RNDisplayGate *gate,unsigned fps,unsigned number) {
    return RNShouldRenderWire(gate,RNWireFPS,fps,number);
}
