// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>

// rgb709 expands studio levels and inverts the Y'CbCr matrix. The resulting
// BGRA8Unorm values are still transfer-encoded. Desktop SDR normally uses
// sRGB. Never tag those values with the destination display's ICC profile.
typedef enum { RNDesktopSDR, RNVideoSDR, RNUnmanaged } RNSourceColor;
static inline RNSourceColor RNValidSourceColor(NSInteger value) {
    return value==RNVideoSDR ? RNVideoSDR : value==RNUnmanaged ? RNUnmanaged : RNDesktopSDR;
}
static inline void RNApplySourceColor(CAMetalLayer *layer,RNSourceColor source) {
    if (!layer) return;
    CGColorSpaceRef space=source==RNUnmanaged ? NULL : CGColorSpaceCreateWithName(
        source==RNVideoSDR ? kCGColorSpaceITUR_709 : kCGColorSpaceSRGB);
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    layer.colorspace=space;
    [CATransaction commit];
    if (space) CGColorSpaceRelease(space);
}
