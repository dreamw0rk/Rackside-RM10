// SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>
#import "PCKeys.h"

@interface PRKeyDeck : UIView
@property(nonatomic,copy) BOOL (^sendStroke)(PRStroke stroke);
- (void)reset;
@end
