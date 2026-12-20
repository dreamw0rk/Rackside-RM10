// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import "../prizma-ios/Connections.h"

typedef NS_ENUM(NSInteger, RNProfile) { RNHome, RNVPN, RNExternal, RNProfileCount };
static NSString *const RNAutoExternal=@"auto-external";

// Main thread only. The identity and TLS pin always belong to the host.
@interface RNProfiles : NSObject
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults;
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults supportRoot:(NSString *)root;
@property(nonatomic,readonly) NSArray<PRConnection *> *connections;
- (PRConnection *)connectionForHost:(NSString *)host;
- (NSString *)saveConnection:(PRConnection *)item replacing:(PRConnection *)original;
- (BOOL)removeConnection:(PRConnection *)item;
- (BOOL)selectConnection:(PRConnection *)item;
- (void)didConnect:(NSString *)host;
@property(nonatomic,readonly) RNProfile active;
@property(nonatomic,readonly) NSDictionary *settings;
- (NSDictionary *)settingsForProfile:(RNProfile)profile;
- (void)select:(RNProfile)profile;
- (void)update:(NSDictionary *)changes;
- (NSString *)stringForKey:(NSString *)key;
- (NSInteger)integerForKey:(NSString *)key;
- (BOOL)boolForKey:(NSString *)key;
@end
