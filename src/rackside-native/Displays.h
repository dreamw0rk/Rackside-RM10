// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#import "Profiles.h"

// An explicit selection uses a stable UUID. Empty follows the window.
// Auto can drive HDMI only when exactly one external display is available.
static inline NSScreen *RNSingleExternal(NSArray<NSScreen *> *screens,
                                         boolean_t (*builtIn)(CGDirectDisplayID)) {
    NSScreen *candidate=nil;
    for (NSScreen *screen in screens) {
        NSNumber *number=screen.deviceDescription[@"NSScreenNumber"];
        if (!number || builtIn(number.unsignedIntValue)) continue;
        if (candidate) return nil;
        candidate=screen;
    }
    return candidate;
}
static inline NSString *RNDisplayKey(NSScreen *screen) {
    NSNumber *number=screen.deviceDescription[@"NSScreenNumber"];
    if (!number) return nil;
    CFUUIDRef uuid=CGDisplayCreateUUIDFromDisplayID(number.unsignedIntValue);
    if (!uuid) return nil;
    NSString *key=CFBridgingRelease(CFUUIDCreateString(NULL,uuid));
    CFRelease(uuid);
    return key;
}
static inline NSScreen *RNFindDisplay(NSString *key) {
    if (!key.length) return nil;
    if ([key isEqual:RNAutoExternal]) return RNSingleExternal(NSScreen.screens,CGDisplayIsBuiltin);
    for (NSScreen *screen in NSScreen.screens)
        if ([key isEqual:RNDisplayKey(screen)]) return screen;
    return nil;
}
static inline NSRect RNFitWindow(NSRect frame,NSRect usable) {
    if (NSIsEmptyRect(usable)) return frame;
    CGFloat w=MIN(NSWidth(frame),NSWidth(usable));
    CGFloat h=MIN(NSHeight(frame),NSHeight(usable));
    return NSMakeRect(floor(NSMidX(usable)-w/2),floor(NSMidY(usable)-h/2),w,h);
}

static inline CGSize RNDisplayPixels(NSScreen *screen) {
    if (!screen) return CGSizeZero;
    NSNumber *number=screen.deviceDescription[@"NSScreenNumber"];
    CGDisplayModeRef mode=number ? CGDisplayCopyDisplayMode(number.unsignedIntValue) : NULL;
    NSRect frame=screen.frame;
    CGSize pixels=[screen convertRectToBacking:frame].size;
    if (mode) {
        pixels=CGSizeMake(CGDisplayModeGetPixelWidth(mode),CGDisplayModeGetPixelHeight(mode));
        CGDisplayModeRelease(mode);
    }
    if (NSHeight(frame)<=0 || NSWidth(frame)<=0) return CGSizeZero;
    NSEdgeInsets inset=screen.safeAreaInsets;
    pixels.height*=1-(inset.top+inset.bottom)/NSHeight(frame);
    pixels.width*=1-(inset.left+inset.right)/NSWidth(frame);
    return pixels;
}
