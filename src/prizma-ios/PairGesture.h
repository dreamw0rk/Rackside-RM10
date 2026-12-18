// SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>
#import "Desktop.h"

@interface PRPairGesture : UIGestureRecognizer
@property(nonatomic) BOOL magnified;
@property(nonatomic,readonly) PRPairAction intent;
@property(nonatomic,readonly) CGPoint anchor,centre;
@property(nonatomic,readonly) CGFloat factor,wheel;
@end
