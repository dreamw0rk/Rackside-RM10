// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#import <CoreVideo/CoreVideo.h>

// Retain a decoded frame only for an explicit selection. No screen recording,
// whole-screen OCR, temporary images or clipboard reads.
@interface PZTextCapture : NSView
- (instancetype)initWithFrame:(NSRect)bounds close:(void (^)(BOOL copied))close;
- (void)acceptFrame:(CVPixelBufferRef)pixelBuffer;
+ (void)prepareRecognition;
- (void)disableDirectCopy;
- (void)invalidate;
@end
