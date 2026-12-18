// SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>

#include "InputState.h"
#import "PairGesture.h"
#import "PCKeys.h"
@interface RemoteInput : NSObject
- (instancetype)initWithPad:(UIView *)pad localTest:(BOOL)test;
@property(nonatomic,copy) void (^onProbe)(PRProbe state);
@property(nonatomic,copy) void (^onHardware)(BOOL keys,BOOL mouse);
@property(nonatomic,copy) void (^onTransform)(BOOL begin,CGPoint anchor,CGPoint centre,CGFloat factor);
@property(nonatomic,copy) PRPointerTarget (^targetAt)(CGPoint point,BOOL dragging);
@property(nonatomic) BOOL magnified;
@property(nonatomic) BOOL directTouch;
- (BOOL)stroke:(PRStroke)stroke;
- (void)reportHardware;
@property(nonatomic) BOOL enabled;
@end
