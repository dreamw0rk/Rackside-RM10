// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>

@interface PZDevicePane : NSView
- (instancetype)initWithFrame:(NSRect)frame host:(NSString *)host back:(void (^)(void))back;
- (void)start;
- (void)updateSession:(BOOL)inSession pin:(NSString *)pin;
- (void)stop;
@end
