// SPDX-License-Identifier: GPL-3.0-or-later
#import "Profiles.h"
#import "StreamSettings.h"

static NSString *const storageKey=@"PrizmaProfilesV1";
static NSString *const playbackKey=@"PrizmaPlaybackByHostV1";
static NSString *const selectionKey=@"PrizmaSelectedHostV1";
static NSArray<NSString *> *profileKeys(void) { return @[@"home",@"vpn",@"external"]; }
static NSArray<NSString *> *playbackKeys(void) {
    // An expected PC layout belongs to the destination, unlike the Mac's
    // preferred shortcut and paste behavior. Unknown is distinct from EN.
    return @[@"HDMIMode",@"DisplayFPS",@"VideoMbps",@"ChromaMode",@"Detail422",@"BaseOnly",@"HDMIAudio",
             @"TypingRussian",@"LayoutUncertain"];
}
static NSDictionary *defaultPlayback(NSString *key) {
    return @{@"HDMIMode":[key isEqual:@"external"] ? @"display" : @"auto",
             @"DisplayFPS":@60,@"VideoMbps":[key isEqual:@"vpn"] ? @30 : @60};
}
static void resetPlayback(NSMutableDictionary *profile,NSString *key) {
    [profile removeObjectsForKeys:playbackKeys()];
    [profile addEntriesFromDictionary:defaultPlayback(key)];
}

// Only ordinary preferences may cross this boundary. In particular never
// import credentials, pairing maps or information about a running session.
static NSDictionary *preferences(id source) {
    NSMutableDictionary *result=[NSMutableDictionary dictionary];
    for (NSString *key in @[@"Host",@"HDMIMode",@"SessionDisplay"]) {
        id value=[source objectForKey:key];
        if ([value isKindOfClass:NSString.class]) result[key]=value;
    }
    for (NSString *key in @[@"DisplayFPS",@"VideoMbps",@"ChromaMode",@"Detail422",@"BaseOnly",
            @"EnterFullscreen",@"ViewOnly",@"Reconnect",@"AutoQuality",@"LocalCursor",@"FastPointer",
            @"HDMIAudio",@"MacShortcuts",@"ReverseScroll",@"NoMomentum",@"ScrollPercent",@"Pacing",
            @"SourceColor",@"ScaleMode",@"Sharpness",@"BetterChroma",@"TextColor",@"FastMotion",@"AdaptiveBitrate",
            @"KeySet",@"TypingRussian",@"LayoutUncertain",@"TypingMethod",@"TypingRate",
            @"LayoutShortcut",@"FollowMacLayout",@"QuickPaste"]) {
        id value=[source objectForKey:key];
        if ([value isKindOfClass:NSNumber.class]) result[key]=value;
    }
    NSArray *favorites=[source objectForKey:@"SessionFavorites"];
    if ([favorites isKindOfClass:NSArray.class] && favorites.count<=3) {
        NSMutableOrderedSet *clean=[NSMutableOrderedSet orderedSet];
        for (id value in favorites) {
            if (![value isKindOfClass:NSNumber.class]) continue;
            NSInteger tag=[value integerValue];
            if ((tag>=1 && tag<=8) || (tag>=101 && tag<=106)) [clean addObject:@(tag)];
        }
        if (clean.count==favorites.count) result[@"SessionFavorites"]=clean.array;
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
    PRConnectionStore *_store;
    NSMutableDictionary<NSString *,NSDictionary *> *_playback;
    NSString *_selection;
}
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults {
    NSString *root=defaults==NSUserDefaults.standardUserDefaults ?
        NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory,NSUserDomainMask,YES).firstObject : nil;
    return [self initWithDefaults:defaults supportRoot:root];
}
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults supportRoot:(NSString *)root {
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
            @"ScaleMode":@1,@"EnterFullscreen":@(external),
            @"SessionDisplay":external ? RNAutoExternal : @""} mutableCopy];
        [values addEntriesFromDictionary:defaultPlayback(key)];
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
    _store=[[PRConnectionStore alloc] initWithDefaults:defaults];
    NSDictionary *prior=[defaults dictionaryForKey:playbackKey];
    if (!prior) [self importConnections:root];
    _playback=[NSMutableDictionary dictionary];
    for (PRConnection *item in _store.connections)
        _playback[item.host]=[self playbackForHost:item.host stored:prior[item.host]];
    if (![prior isEqual:_playback]) [defaults setObject:_playback forKey:playbackKey];
    NSString *selected=[defaults stringForKey:selectionKey];
    if (selected && _playback[selected]) _selection=selected;
    return self;
}
- (void)importConnections:(NSString *)root {
    NSMutableArray *hosts=[NSMutableArray array];
    for (NSString *key in profileKeys()) {
        NSString *host=_profiles[key][@"Host"];
        if (host) [hosts addObject:host];
    }
    [hosts addObjectsFromArray:[_defaults dictionaryForKey:@"PairedProfiles"].allKeys ?: @[]];
    // Import only addresses. Never read identity contents or follow the old profile paths.
    NSFileManager *files=NSFileManager.defaultManager;
    if (root) for (NSString *folder in @[@"Prizma",@"Rackside Native"]) {
        NSString *dir=[root stringByAppendingPathComponent:folder];
        for (NSString *ip in [files contentsOfDirectoryAtPath:dir error:nil]) {
            if (!RNLocalIPv4(ip)) continue;
            NSString *identity=[[dir stringByAppendingPathComponent:ip] stringByAppendingPathComponent:@"identity.plist"];
            if ([files fileExistsAtPath:identity]) [hosts addObject:ip];
        }
    }
    [_store importPairedHosts:hosts];
}
// New destinations get safe playback defaults, including when the previous
// one requested RGB or audio. Input policy and display selection stay local to the profile.
- (NSDictionary *)playbackForHost:(NSString *)host stored:(id)stored {
    NSMutableDictionary *result=[NSMutableDictionary dictionary];
    for (NSString *key in profileKeys()) {
        NSDictionary *source=[stored isKindOfClass:NSDictionary.class] ? stored[key] : nil;
        if (![source isKindOfClass:NSDictionary.class])
            source=[host isEqual:_profiles[key][@"Host"]] ? _profiles[key] : @{};
        NSDictionary *values=preferences(source);
        NSMutableDictionary *settings=[defaultPlayback(key) mutableCopy];
        for (NSString *field in playbackKeys()) if (values[field]) settings[field]=values[field];
        // Older versions stored one expectation per profile. Do not assign
        // this guess to multiple saved computers during the first load.
        if (!settings[@"TypingRussian"] && [host isEqual:_profiles[key][@"Host"]] &&
            _store.connections.count==1 && _profiles[key][@"TypingRussian"]) {
            settings[@"TypingRussian"]=_profiles[key][@"TypingRussian"];
            settings[@"LayoutUncertain"]=_profiles[key][@"LayoutUncertain"] ?: @NO;
        }
        result[key]=[settings copy];
    }
    return [result copy];
}
- (NSArray<PRConnection *> *)connections { return _store.connections; }
- (PRConnection *)connectionForHost:(NSString *)host { return [_store connectionForHost:host]; }
- (BOOL)selectConnection:(PRConnection *)item {
    if (!item || ![_store isCurrent:item] || !_playback[item.host]) return NO;
    _selection=[item.host copy];
    [_defaults setObject:_selection forKey:selectionKey];
    return YES;
}
- (void)replaceHost:(NSString *)old with:(NSString *)host {
    if (old && ![old isEqual:host]) {
        for (NSString *key in profileKeys()) {
            if (![old isEqual:_profiles[key][@"Host"]]) continue;
            NSMutableDictionary *base=[_profiles[key] mutableCopy];
            base[@"Host"]=host ?: @"";
            resetPlayback(base,key);
            _profiles[key]=[base copy];
        }
        if ([old isEqual:_selection]) {
            _selection=[host copy];
            if (host) [_defaults setObject:host forKey:selectionKey];
            else [_defaults removeObjectForKey:selectionKey];
        }
        if (host) {
            NSMutableDictionary *moved=[_playback[old] mutableCopy];
            for (NSString *key in profileKeys()) {
                NSMutableDictionary *values=[moved[key] mutableCopy];
                if (values[@"TypingRussian"]) values[@"LayoutUncertain"]=@YES;
                if (values) moved[key]=[values copy];
            }
            if (moved) _playback[host]=[moved copy];
        }
        [_playback removeObjectForKey:old];
        [self save];
    }
    if (host && !_playback[host]) _playback[host]=[self playbackForHost:host stored:nil];
    [_defaults setObject:_playback forKey:playbackKey];
}
- (NSString *)saveConnection:(PRConnection *)item replacing:(PRConnection *)original {
    NSString *error=[_store save:item replacing:original];
    if (!error) [self replaceHost:original.host with:item.host];
    return error;
}
- (BOOL)removeConnection:(PRConnection *)item {
    if (![_store remove:item]) return NO;
    [self replaceHost:item.host with:nil];
    return YES;
}
- (void)didConnect:(NSString *)host {
    if (!RNLocalIPv4(host)) return;
    if (![_store connectionForHost:host])
        [self saveConnection:[[PRConnection alloc] initWithHost:host] replacing:nil];
    [_store didConnect:host];
}
- (void)save {
    NSMutableDictionary *snapshot=[_profiles mutableCopy];
    snapshot[@"active"]=profileKeys()[_active];
    [_defaults setObject:snapshot forKey:storageKey];
}
- (NSDictionary *)settingsForProfile:(RNProfile)profile {
    NSString *key=profileKeys()[profile];
    NSDictionary *base=_profiles[key];
    NSString *host=_selection ?: base[@"Host"];
    NSDictionary *playback=host ? _playback[host][key] : nil;
    if (!playback) return base;
    NSMutableDictionary *settings=[base mutableCopy];
    [settings removeObjectsForKeys:playbackKeys()];
    [settings addEntriesFromDictionary:playback];
    settings[@"Host"]=host;
    return [settings copy];
}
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
    NSString *key=profileKeys()[_active];
    NSString *previous=_selection ?: _profiles[key][@"Host"];
    NSMutableDictionary *patch=[preferences(changes) mutableCopy];
    if (_selection && patch[@"Host"]) {
        if ([_selection isEqual:patch[@"Host"]]) [patch removeObjectForKey:@"Host"];
        else {
            _selection=nil;
            [_defaults removeObjectForKey:selectionKey];
        }
    }
    NSString *host=_selection ?: patch[@"Host"] ?: _profiles[key][@"Host"];
    if (host && _playback[host]) {
        NSMutableDictionary *modes=[_playback[host] mutableCopy];
        NSMutableDictionary *stream=[modes[key] mutableCopy];
        for (NSString *field in playbackKeys()) if (patch[field]) {
            stream[field]=patch[field];
            [patch removeObjectForKey:field];
        }
        if (![stream isEqual:modes[key]]) {
            modes[key]=[stream copy];
            _playback[host]=[modes copy];
            [_defaults setObject:_playback forKey:playbackKey];
        }
    }
    NSMutableDictionary *next=[_profiles[key] mutableCopy];
    // A manual edit can go through a blank or incomplete IP. Drop the old
    // media preferences on departure, before a new host can inherit them.
    if (patch[@"Host"] && previous.length && ![previous isEqual:host]) resetPlayback(next,key);
    [next addEntriesFromDictionary:patch];
    if ([next isEqual:_profiles[key]]) return;
    _profiles[key]=[next copy];
    [self save];
}
@end
