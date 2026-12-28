// SPDX-License-Identifier: GPL-3.0-or-later
static void checkSavedHosts(void) {
    NSString *nonce=NSUUID.UUID.UUIDString;
    NSString *name=[@"local.mindw0rk.Prizma.saved-tests." stringByAppendingString:nonce];
    NSUserDefaults *defaults=[[NSUserDefaults alloc] initWithSuiteName:name];
    NSString *root=[NSTemporaryDirectory() stringByAppendingPathComponent:nonce];
    NSString *a=@"10.0.0.8",*b=@"192.168.10.23",*c=@"172.16.0.4";
    NSFileManager *files=NSFileManager.defaultManager;
    for (NSString *folder in @[@"Prizma/172.16.0.4",@"Rackside Native/192.168.10.23",@"Prizma/8.8.8.8"]) {
        NSString *dir=[root stringByAppendingPathComponent:folder];
        assert([files createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]);
        assert([@"fixture-secret" writeToFile:[dir stringByAppendingPathComponent:@"identity.plist"]
            atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    }
    [defaults setObject:@{@"active":@"home",
        @"home":@{@"Host":a,@"VideoMbps":@50,@"HDMIAudio":@YES,@"ChromaMode":@444,@"ViewOnly":@YES},
        @"vpn":@{@"Host":b,@"VideoMbps":@10,@"DisplayFPS":@30},
        @"external":@{@"Host":a,@"HDMIMode":@"1920x1200"}} forKey:@"PrizmaProfilesV1"];
    NSDictionary *paths=@{a:@"/keep/path",@"203.0.113.8":@"/private/invalid"};
    [defaults setObject:paths forKey:@"PairedProfiles"];
    RNProfiles *p=[[RNProfiles alloc] initWithDefaults:defaults supportRoot:root];
    assert(p.connections.count==3 && [p connectionForHost:a] && [p connectionForHost:b] && [p connectionForHost:c]);
    [p update:@{@"TypingRussian":@YES,@"LayoutUncertain":@NO}];
    assert([p boolForKey:@"TypingRussian"]);
    assert([p boolForKey:@"HDMIAudio"] && [p integerForKey:@"VideoMbps"]==50);
    for (NSString *key in @[@"PrizmaPlaybackByHostV1",@"PrizmaConnections.v1"]) {
        NSString *stored=[[defaults objectForKey:key] description];
        assert(![stored containsString:@"fixture-secret"] && ![stored containsString:@"/keep/path"]);
    }
    PRConnection *original=[p connectionForHost:a], *favorite=[original copy];
    favorite.favorite=YES; favorite.name=@"  Рабочий ПК ";
    assert(![p saveConnection:favorite replacing:original]);
    assert(![p selectConnection:original] && ![p removeConnection:original]);
    assert([p saveConnection:favorite replacing:nil]);
    assert([p saveConnection:[[PRConnection alloc] initWithHost:@"8.8.8.8"] replacing:nil]);
    assert([p selectConnection:[p connectionForHost:b]]);
    assert(![p boolForKey:@"HDMIAudio"] && ![p integerForKey:@"ChromaMode"] && [p boolForKey:@"ViewOnly"]);
    assert(!p.settings[@"TypingRussian"]);
    [p update:@{@"TypingRussian":@NO,@"LayoutUncertain":@YES}];
    assert([p selectConnection:[p connectionForHost:a]]);
    assert([p boolForKey:@"TypingRussian"] && ![p boolForKey:@"LayoutUncertain"]);
    assert([p selectConnection:[p connectionForHost:b]]);
    assert([p.settings[@"TypingRussian"] isEqual:@NO] && [p boolForKey:@"LayoutUncertain"]);
    [p update:@{@"LayoutUncertain":@NO}];
    assert(![p boolForKey:@"Detail422"]);
    [p update:@{@"Host":b,@"VideoMbps":@20,@"HDMIMode":@"2560x1440",@"DisplayFPS":@15,@"ChromaMode":@422,@"Detail422":@YES}];
    [p select:RNVPN];
    assert(![p boolForKey:@"Detail422"]);
    assert([[p stringForKey:@"Host"] isEqual:b] && [p integerForKey:@"VideoMbps"]==10);
    assert([p selectConnection:favorite] && [p integerForKey:@"VideoMbps"]==30);
    assert([[p settingsForProfile:RNExternal][@"HDMIMode"] isEqual:@"1920x1200"]);
    [p select:RNHome];
    assert([p integerForKey:@"VideoMbps"]==50 && [p integerForKey:@"ChromaMode"]==444 && [p boolForKey:@"HDMIAudio"]);
    assert(![p boolForKey:@"Detail422"]);
    assert([p selectConnection:[p connectionForHost:b]]);
    assert(![p.connections.firstObject.host isEqual:b]); // Inspection is not a successful connection.
    [p didConnect:b];
    p=[[RNProfiles alloc] initWithDefaults:defaults supportRoot:root];
    assert([[p stringForKey:@"Host"] isEqual:b] && [p.connections.firstObject.host isEqual:b]);
    assert([p boolForKey:@"Detail422"]);
    assert([p.settings[@"TypingRussian"] isEqual:@NO] && ![p boolForKey:@"LayoutUncertain"]);
    assert([p integerForKey:@"VideoMbps"]==20 && [p integerForKey:@"DisplayFPS"]==15);
    assert([[p stringForKey:@"HDMIMode"] isEqual:@"2560x1440"] && [p integerForKey:@"ChromaMode"]==422);
    assert([p connectionForHost:a].favorite && [[p connectionForHost:a].title isEqual:@"Рабочий ПК"]);
    PRConnection *old=[p connectionForHost:b],*moved=[old copy];
    moved.host=a;
    assert([p saveConnection:moved replacing:old]);
    moved.host=@"172.31.0.33";
    assert(![p saveConnection:moved replacing:old]);
    assert([[p stringForKey:@"Host"] isEqual:moved.host] && [p integerForKey:@"VideoMbps"]==20);
    assert([p boolForKey:@"LayoutUncertain"]);
    puts("Saved PC layouts, unknown vs EN, custom IP and host isolation OK");
    assert([p removeConnection:moved] && [p removeConnection:[p connectionForHost:c]]);
    p=[[RNProfiles alloc] initWithDefaults:defaults supportRoot:root];
    assert(p.connections.count==1 && ![p connectionForHost:b] && ![p connectionForHost:c]);
    assert([files fileExistsAtPath:[root stringByAppendingPathComponent:@"Rackside Native/192.168.10.23/identity.plist"]]);
    assert([[defaults dictionaryForKey:@"PairedProfiles"] isEqual:paths]);
    [p update:@{@"Host":@""}];
    [p update:@{@"Host":c}];
    assert(![p boolForKey:@"HDMIAudio"] && ![p integerForKey:@"ChromaMode"]);
    assert([[p stringForKey:@"HDMIMode"] isEqual:@"auto"] && [p boolForKey:@"ViewOnly"]);
    [p update:@{@"VideoMbps":@40}];
    assert(![p connectionForHost:c]);
    [p didConnect:c];
    assert([p.connections.firstObject.host isEqual:c] && [p integerForKey:@"VideoMbps"]==40);
    assert([files removeItemAtPath:root error:nil]);
    [defaults removePersistentDomainForName:name];
    puts("Saved Mac connections, private host import, selected IP, per-profile playback, recency, address changes and removal OK");
}
