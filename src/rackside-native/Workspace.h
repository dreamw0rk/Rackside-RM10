// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>

@interface RNPalette : NSObject <NSTableViewDelegate,NSTableViewDataSource,NSSearchFieldDelegate,NSWindowDelegate>
@property(nonatomic,readonly) NSPanel *panel;
- (instancetype)initWithItems:(NSArray<NSMenuItem *> *)items;
- (void)showIn:(NSWindow *)parent action:(void (^)(NSMenuItem *))action;
@end

typedef struct { double time,values[9]; } RNSample;
@interface RNHistory : NSView
@property(nonatomic,copy) NSString *status;
- (void)append:(RNSample)sample;
- (void)reset;
@end
