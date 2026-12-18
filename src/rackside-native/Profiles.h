// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

typedef NS_ENUM(NSInteger, RNProfile) { RNHome, RNVPN, RNExternal, RNProfileCount };
static NSString *const RNAutoExternal=@"auto-external";

// Main thread only. The identity and TLS pin always belong to the host.
@interface RNProfiles : NSObject
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults;
@property(nonatomic,readonly) RNProfile active;
@property(nonatomic,readonly) NSDictionary *settings;
- (NSDictionary *)settingsForProfile:(RNProfile)profile;
- (void)select:(RNProfile)profile;
- (void)update:(NSDictionary *)changes;
- (NSString *)stringForKey:(NSString *)key;
- (NSInteger)integerForKey:(NSString *)key;
- (BOOL)boolForKey:(NSString *)key;
@end
