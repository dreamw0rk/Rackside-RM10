// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "KeyboardTools.h"

@interface RNTypingDialog : NSObject
- (instancetype)initWithText:(NSString *)text host:(NSString *)host settings:(NSDictionary *)settings;
@property(nonatomic,readonly) NSAlert *alert;
@property(nonatomic,readonly) RNTypingPlan *plan;
@property(nonatomic,readonly) NSDictionary *preferences;
@end

@interface RNShortcutEditor : NSObject
- (instancetype)initWithSettings:(NSDictionary *)settings profile:(NSString *)name;
@property(nonatomic,readonly) NSAlert *alert;
@property(nonatomic,readonly) NSDictionary *preferences;
@end
