// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import <CoreVideo/CoreVideo.h>

// The mask belongs to one access unit. Only the decoded side image can
// be reused, and only when a matching generation accompanies the base.
enum { RN444MaskBytes=203, RN444Tiles=1620 };
typedef struct {
    uint32_t generation;
    unsigned tiles;
    uint8_t mask[RN444MaskBytes];
} RN444Tag;
@interface RNChroma444 : NSObject
- (instancetype)initWithWide:(BOOL)wide;
- (RN444Tag)parse:(const uint8_t *)au length:(size_t)length;
- (CVPixelBufferRef)copyDetail:(uint32_t)generation CF_RETURNS_RETAINED;
@end
