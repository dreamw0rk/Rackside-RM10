// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>


// Both apps use a deterministic decorative screen for the same host.
// This is not a network check or a remotely captured thumbnail.
static inline NSUInteger PRMonitorPalette(NSString *host) {
    NSArray<NSString *> *parts=[host componentsSeparatedByString:@"."];
    if (parts.count!=4) return 0;
    return (2*((NSUInteger)parts[2].integerValue%3+(NSUInteger)parts[3].integerValue%3))%3;
}

// Local connection preferences only. Pairing identities stay in the Keychain.
@interface PRConnection : NSObject <NSCopying>
@property(nonatomic,copy) NSString *host, *name, *mode;
@property(nonatomic) unsigned mbps, fps;
@property(nonatomic) BOOL adaptive, audio, favorite, detail422;
@property(nonatomic,readonly) NSString *title;
- (instancetype)initWithHost:(NSString *)host;
@end

@interface PRConnectionStore : NSObject
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults;
// nil means the Keychain is temporarily unavailable. Retry after unlocking.
- (void)importPairedHosts:(NSArray<NSString *> *)hosts;
- (NSArray<PRConnection *> *)connections;
- (PRConnection *)connectionForHost:(NSString *)host;
- (BOOL)isCurrent:(PRConnection *)connection;
// Return a localized validation or stale-edit message, nil on success.
- (NSString *)save:(PRConnection *)connection replacing:(PRConnection *)original;
- (BOOL)remove:(PRConnection *)connection;
- (void)didConnect:(NSString *)host;
@end
