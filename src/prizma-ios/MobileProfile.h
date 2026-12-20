// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
NSDictionary *PRReadProfile(NSString *host);
NSArray<NSString *> *PRPairedHosts(void);
BOOL PRSaveProfile(NSString *host,NSDictionary *profile);
BOOL PRForgetProfile(NSString *host);
@interface PRNode : NSObject
@property(nonatomic, copy) NSString *stringValue;
+ (PRNode *)parse:(NSData *)data;
- (NSArray<PRNode *> *)elementsForName:(NSString *)name;
- (PRNode *)attributeForName:(NSString *)name;
@end
