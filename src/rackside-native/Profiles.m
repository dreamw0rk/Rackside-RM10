// SPDX-License-Identifier: GPL-3.0-or-later
#import "Profiles.h"

static NSString *const storageKey=@"PrizmaProfilesV1";
static NSArray<NSString *> *profileKeys(void) { return @[@"home",@"vpn",@"external"]; }

// Only ordinary preferences may cross this boundary. In particular never
// import credentials, pairing maps or information about a running session.
static NSDictionary *preferences(id source) {
    NSMutableDictionary *result=[NSMutableDictionary dictionary];
    for (NSString *key in @[@"Host",@"HDMIMode",@"SessionDisplay"]) {
        id value=[source objectForKey:key];
        if ([value isKindOfClass:NSString.class]) result[key]=value;
    }
    for (NSString *key in @[@"DisplayFPS",@"VideoMbps",@"ChromaMode",@"BaseOnly",
            @"EnterFullscreen",@"ViewOnly",@"Reconnect",@"AutoQuality",@"LocalCursor",
            @"HDMIAudio",@"MacShortcuts",@"ReverseScroll",@"NoMomentum",@"ScrollPercent",@"Pacing",
            @"SourceColor",@"ScaleMode",@"Sharpness",@"BetterChroma",@"AdaptiveBitrate",
            @"KeySet",@"TypingRussian",@"TypingMethod",@"TypingRate"]) {
        id value=[source objectForKey:key];
        if ([value isKindOfClass:NSNumber.class]) result[key]=value;
    }
    // Admit only the fixed numeric shortcut schema, never pasted strings.
    for (NSString *key in @[@"AstraKeys",@"CitrixKeys"]) {
        NSArray *rows=[source objectForKey:key];
        if (![rows isKindOfClass:NSArray.class] || rows.count!=6) continue;
        BOOL valid=YES;
        for (NSArray *row in rows) {
            if (![row isKindOfClass:NSArray.class] || row.count!=3) { valid=NO; break; }
            for (id cell in row) if (![cell isKindOfClass:NSNumber.class]) valid=NO;
        }
        if (valid) result[key]=rows;
    }
    return result;
}

@implementation RNProfiles {
    NSUserDefaults *_defaults;
    NSMutableDictionary<NSString *,NSDictionary *> *_profiles;
}
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults {
    if (!(self=[super init])) return nil;
    _defaults=defaults;
    NSDictionary *saved=[defaults dictionaryForKey:storageKey];
    _profiles=[NSMutableDictionary dictionary];
    NSUInteger index=[profileKeys() indexOfObject:saved[@"active"] ?: @""];
    _active=index<RNProfileCount ? (RNProfile)index : RNHome;
    // Snapshot 0.16 once. Running the older app later must not overwrite a
    // customized profile. Keep view-only and input preferences on migration.
    NSDictionary *legacy=saved ? @{} : preferences(defaults);
    for (NSString *key in profileKeys()) {
        NSDictionary *stored=saved[key];
        BOOL external=[key isEqual:@"external"];
        NSMutableDictionary *values=[@{@"Reconnect":@YES,@"AutoQuality":@YES,@"LocalCursor":@YES,
            @"ScaleMode":@1,@"DisplayFPS":@60,@"VideoMbps":[key isEqual:@"vpn"] ? @30 : @60,
            @"EnterFullscreen":@(external),@"HDMIMode":external ? @"display" : @"auto",
            @"SessionDisplay":external ? RNAutoExternal : @""} mutableCopy];
        if ([stored isKindOfClass:NSDictionary.class]) {
            [values addEntriesFromDictionary:preferences(stored)];
        } else if ([key isEqual:@"home"]) {
            [values addEntriesFromDictionary:legacy];
        } else {
            for (NSString *setting in @[@"Host",@"ViewOnly",@"Reconnect",@"LocalCursor",
                    @"MacShortcuts",@"ReverseScroll",@"NoMomentum",@"ScrollPercent"])
                if (legacy[setting]) values[setting]=legacy[setting];
        }
        _profiles[key]=[values copy];
    }
    if (!saved) [self save];
    return self;
}
- (void)save {
    NSMutableDictionary *snapshot=[_profiles mutableCopy];
    snapshot[@"active"]=profileKeys()[_active];
    [_defaults setObject:snapshot forKey:storageKey];
}
- (NSDictionary *)settingsForProfile:(RNProfile)profile { return _profiles[profileKeys()[profile]]; }
- (NSDictionary *)settings { return [self settingsForProfile:_active]; }
- (NSString *)stringForKey:(NSString *)key { return self.settings[key]; }
- (NSInteger)integerForKey:(NSString *)key { return [self.settings[key] integerValue]; }
- (BOOL)boolForKey:(NSString *)key { return [self.settings[key] boolValue]; }
- (void)select:(RNProfile)profile {
    if (profile<0 || profile>=RNProfileCount || profile==_active) return;
    NSString *host=self.settings[@"Host"];
    _active=profile;
    // Fresh installation, no legacy address. Seed a never-edited destination
    // once, preserving even an explicitly cleared address on later switches.
    if (host.length && !self.settings[@"Host"]) [self update:@{@"Host":host}];
    else [self save];
}
- (void)update:(NSDictionary *)changes {
    NSMutableDictionary *next=[self.settings mutableCopy];
    [next addEntriesFromDictionary:preferences(changes)];
    if ([next isEqual:self.settings]) return;
    _profiles[profileKeys()[_active]]=[next copy];
    [self save];
}
@end
