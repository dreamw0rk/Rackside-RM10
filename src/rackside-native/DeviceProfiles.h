// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "Native.h"
#import "Profiles.h"

static NSString *const PZSystems=@"PrizmaOSByHost.v1";

static NSString *PZSupport(void) {
    return NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory,NSUserDomainMask,YES).firstObject;
}

// A stock RM10 and Prizma OS may have different pinned identities at one IP.
// Reuse an existing test identity in place. Never copy or probe a second pin.
static NSString *PZOSDirectory(NSString *root,NSString *host) {
    if (![Control valid:host]) return nil;
    NSString *daily=[[root stringByAppendingPathComponent:@"Prizma/PrizmaOS"] stringByAppendingPathComponent:host];
    NSString *trial=[[root stringByAppendingPathComponent:
        @"Prizma Admin/RM10-2Q16-test/Library/Application Support/Prizma"] stringByAppendingPathComponent:host];
    NSFileManager *fm=NSFileManager.defaultManager;
    if (![fm fileExistsAtPath:[daily stringByAppendingPathComponent:@"identity.plist"]] &&
        [fm fileExistsAtPath:[trial stringByAppendingPathComponent:@"identity.plist"]]) return trial;
    return daily;
}
static BOOL PZUsesOS(NSUserDefaults *defaults,NSString *root,NSString *host) {
    if (![Control valid:host]) return NO;
    id selection=[defaults dictionaryForKey:PZSystems][host];
    if ([selection isKindOfClass:NSNumber.class]) return [selection boolValue];
    NSString *dir=PZOSDirectory(root,host);
    return [NSFileManager.defaultManager fileExistsAtPath:[dir stringByAppendingPathComponent:@"identity.plist"]];
}
static Control *PZControl(NSString *host,NSUserDefaults *defaults) {
    (void)defaults;
    if (![Control valid:host]) return nil;
    return [[Control alloc] initWithHost:host identityDirectory:PZOSDirectory(PZSupport(),host)];
}

static void PZImportClient(NSUserDefaults *defaults,NSDictionary *prior) {
    if ([defaults boolForKey:@"PrizmaImported026"]) return;
    for (NSString *key in @[@"PrizmaProfilesV1",@"PrizmaPlaybackByHostV1",@"PrizmaSelectedHostV1",
        @"PrizmaConnections.v1",@"PrizmaPairedHostsImported.v1",@"PrizmaPendingImportExclusions.v1",
        @"PrizmaAutomaticProfile",@"PrizmaMenuBarIcon",@"ImportedLegacySettings"]) {
        if (prior[key] && ![defaults objectForKey:key]) [defaults setObject:prior[key] forKey:key];
    }
    if ([prior[@"PairedProfiles"] isKindOfClass:NSDictionary.class] && ![defaults objectForKey:@"PairedProfiles"]) {
        NSMutableDictionary *paths=[NSMutableDictionary dictionary];
        for (NSString *host in prior[@"PairedProfiles"]) {
            NSString *path=prior[@"PairedProfiles"][host];
            if ([Control valid:host] && [path isKindOfClass:NSString.class] && path.isAbsolutePath) paths[host]=path;
        }
        [defaults setObject:paths forKey:@"PairedProfiles"];
    }
    [defaults setBool:YES forKey:@"PrizmaImported026"];
}

static void PZImportAdmin(RNProfiles *profiles,NSUserDefaults *defaults,NSString *root) {
    if ([defaults boolForKey:@"PrizmaImportedAdmin031"]) return;
    NSData *data=[NSData dataWithContentsOfFile:[root stringByAppendingPathComponent:@"Prizma Admin/device.json"]];
    id config=data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    NSString *host=[config isKindOfClass:NSDictionary.class] ? config[@"address"] : nil;
    if (![Control valid:host]) return;
    if (![profiles connectionForHost:host]) {
        PRConnection *device=[[PRConnection alloc] initWithHost:host];
        device.name=@"GL-RM10";
        if ([profiles saveConnection:device replacing:nil]) return;
    }
    if (![profiles stringForKey:@"Host"].length || [[profiles stringForKey:@"Host"] isEqual:host])
        [profiles selectConnection:[profiles connectionForHost:host]];
    // A missing trial directory must not silently select a different system on restart.
    if (PZUsesOS(defaults,root,host) && ![defaults dictionaryForKey:PZSystems][host]) {
        NSMutableDictionary *choices=[[defaults dictionaryForKey:PZSystems] mutableCopy] ?: [NSMutableDictionary dictionary];
        choices[host]=@YES;
        [defaults setObject:choices forKey:PZSystems];
    }
    [defaults setBool:YES forKey:@"PrizmaImportedAdmin031"];
}
