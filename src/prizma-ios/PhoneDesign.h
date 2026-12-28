// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <UIKit/UIKit.h>
#import "Connections.h"

UIImage *PRDisplayImage(PRConnection *entry, BOOL thumbnail);
UIView *PRBrandTitle(void);

// A table cell, not an overlay on the live video. Its actions are local
// target/actions on the owning controller, never automatic network calls.
@interface PRConnectionHero : UITableViewCell
@property(nonatomic,readonly) UIButton *connect,*secondary;
@property(nonatomic,readonly) PRConnection *connection;
- (instancetype)initWithEntry:(PRConnection *)entry
                       detail:(BOOL)detail
                       status:(NSString *)status
                       traits:(UITraitCollection *)traits
                        width:(CGFloat)width;
@end
