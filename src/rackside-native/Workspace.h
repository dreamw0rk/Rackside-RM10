// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#include "FrameFlow.h"

@interface RNPalette : NSObject <NSTableViewDelegate,NSTableViewDataSource,NSSearchFieldDelegate,NSWindowDelegate>
@property(nonatomic,readonly) NSPanel *panel;
- (instancetype)initWithItems:(NSArray<NSMenuItem *> *)items;
- (void)showIn:(NSWindow *)parent action:(void (^)(NSMenuItem *))action;
@end

typedef struct { double time,values[9]; RNFlowSummary flow; } RNSample;
NSString *RNGapText(RNFrameGap gap);
NSString *RNGapDetail(RNFrameGap gap);
@interface RNHistory : NSView
@property(nonatomic,copy) NSString *status;
- (void)append:(RNSample)sample;
- (void)reset;
@end
