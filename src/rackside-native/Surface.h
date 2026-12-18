// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#include "Upscale.h"
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CATransaction.h>

// Use the same centered, aspect-fit rectangle as kCAGravityResizeAspect.
// Bounds are in AppKit points, including on a Retina display.
static inline NSRect RNFitRect(NSRect bounds,CGSize size) {
    if (size.width<=0 || size.height<=0 || NSIsEmptyRect(bounds)) return NSZeroRect;
    CGFloat k=MIN(NSWidth(bounds)/size.width,NSHeight(bounds)/size.height);
    return NSMakeRect(NSMidX(bounds)-size.width*k/2,NSMidY(bounds)-size.height*k/2,
                      size.width*k,size.height*k);
}
static inline NSRect RNNativePixels(NSRect bounds,CGSize size,CGFloat scale) {
    if (scale<=0 || size.width<=0 || size.height<=0 || NSWidth(bounds)*scale<size.width ||
        NSHeight(bounds)*scale<size.height) return NSZeroRect;
    return NSMakeRect(round(NSMidX(bounds)*scale-size.width/2)/scale,
                      round(NSMidY(bounds)*scale-size.height/2)/scale,size.width/scale,size.height/scale);
}
static inline CGSize RNRetinaSize(NSRect bounds,CGSize size,CGFloat scale) {
    return RNOutputSize(size,bounds.size,scale,RNRetinaAuto);
}

// The HUD is a sibling of the video. Do not hide the system pointer
// over its controls, even when the underlying HDMI cursor is unknown.
static inline unsigned RNCursorRects(NSRect fit,NSRect panel,NSRect out[4]) {
    if (NSIsEmptyRect(fit)) return 0;
    NSRect skip=NSIntersectionRect(fit,panel);
    if (NSIsEmptyRect(skip)) { out[0]=fit; return 1; }
    unsigned n=0;
    NSRect pieces[]={
        NSMakeRect(NSMinX(fit),NSMinY(fit),NSWidth(fit),NSMinY(skip)-NSMinY(fit)),
        NSMakeRect(NSMinX(fit),NSMaxY(skip),NSWidth(fit),NSMaxY(fit)-NSMaxY(skip)),
        NSMakeRect(NSMinX(fit),NSMinY(skip),NSMinX(skip)-NSMinX(fit),NSHeight(skip)),
        NSMakeRect(NSMaxX(skip),NSMinY(skip),NSMaxX(fit)-NSMaxX(skip),NSHeight(skip))
    };
    for (int i=0;i<4;i++) if (!NSIsEmptyRect(pieces[i])) out[n++]=pieces[i];
    return n;
}

static inline NSRect RNImageRect(NSRect bounds) {
    return RNFitRect(bounds,CGSizeMake(2304,1440));
}

static inline BOOL RNMouseInFrame(NSPoint p,NSRect image,CGSize size,int *x,int *y) {
    if (size.width<=0 || size.height<=0 || NSIsEmptyRect(image) || !NSPointInRect(p,image)) return NO;
    *x=MIN((int)size.width-1,MAX(0,(int)((p.x-NSMinX(image))*size.width/NSWidth(image))));
    *y=MIN((int)size.height-1,MAX(0,(int)((NSMaxY(image)-p.y)*size.height/NSHeight(image))));
    return YES;
}
static inline BOOL RNMousePoint(NSPoint p,NSRect image,int *x,int *y) {
    return RNMouseInFrame(p,image,CGSizeMake(2304,1440),x,y);
}

// The hosted Metal view is the only content in the full-screen window.
// Keep the decoded image at its original pixel size, including on resize.
static inline void RNInstallSizedSurface(NSWindow *window, NSView *video,CGSize size) {
    CAMetalLayer *layer=(CAMetalLayer *)video.layer;
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    window.opaque=YES;
    window.backgroundColor=NSColor.blackColor;
    [video removeFromSuperview];
    video.autoresizingMask=NSViewWidthSizable|NSViewHeightSizable;
    window.contentView=video;
    layer.opaque=YES;
    layer.contentsGravity=kCAGravityResizeAspect;
    layer.backgroundColor=CGColorGetConstantColor(kCGColorBlack);
    layer.drawableSize=size;
    [CATransaction commit];
}
static inline void RNInstallSurface(NSWindow *window, NSView *video) {
    RNInstallSizedSurface(window,video,CGSizeMake(2304,1440));
}
