// SPDX-License-Identifier: GPL-3.0-or-later
#import "Connections.h"

static void checkConnections(void) {
    assert(PRMonitorPalette(@"192.168.10.23")==0);
    assert(PRMonitorPalette(@"10.0.0.8")==1 && PRMonitorPalette(@"172.16.0.4")==2);
    assert(PRMonitorPalette(@"")==0 && PRMonitorPalette(nil)==0);
    NSString *suite=[@"local.prizma.connection-tests." stringByAppendingString:NSUUID.UUID.UUIDString];
    NSUserDefaults *defaults=[[NSUserDefaults alloc] initWithSuiteName:suite];
    NSString *home=@"192.168.10.20", *office=@"172.16.8.1", *spare=@"10.0.0.17";
    assert(RNLocalIPv4(home) && RNLocalIPv4(office) && RNLocalIPv4(spare));
    assert(RNLocalIPv4(@"172.31.255.254"));
    for (id ip in @[@"", @"172.32.1.1", @"172.15.0.1", @"127.0.0.1", @"192.168.3.256",
                     @"169.254.1.1", @"1.1.1.1", @"10.0.0.1:47984", @"10.0.0.1\0abc",
                     @"https://10.1.2.3", @"rm10.local", NSNull.null, @42]) assert(!RNLocalIPv4(ip));
    [defaults setPersistentDomain:@{@"Host":home,@"Resolution":@"1920x1200",@"Rate":@20,
        @"FPS":@30,@"BaseOnly":@YES,@"HDMIAudio":@YES,@"Other":@"unrelated"} forName:suite];
    PRConnectionStore *store=[[PRConnectionStore alloc] initWithDefaults:defaults];
    [store importPairedHosts:nil];
    assert(store.connections.count==1);
    [store importPairedHosts:@[office,home,office,@"1.2.3.4"]];
    assert(store.connections.count==2);
    PRConnection *a=store.connections.firstObject, *b=store.connections.lastObject;
    assert([a.host isEqual:home] && [a.mode isEqual:@"1920x1200"] && a.mbps==20 && a.fps==30 && a.audio && !a.adaptive);
    assert([b.host isEqual:office] && [b.mode isEqual:@"2304x1440"] && b.mbps==60 && b.fps==60 && !b.audio && b.adaptive);
    PRConnection *c=[[PRConnection alloc] initWithHost:@"  10.0.0.17\n"];
    c.name=@"  Серверная 🖥  ";
    c.favorite=YES;
    assert(!a.detail422 && !b.detail422 && !c.detail422);
    c.detail422=YES;
    c.audio=YES;
    assert(![store save:c replacing:nil]);
    assert([c.title isEqual:@"Серверная 🖥"] && [c.host isEqual:spare]);
    assert([store save:c replacing:nil]);
    assert([store save:c replacing:b]);
    assert([store save:[[PRConnection alloc] initWithHost:@"8.8.8.8"] replacing:nil]);
    assert(store.connections.count==3);
    PRConnectionStore *other=[[PRConnectionStore alloc] initWithDefaults:defaults];
    assert([other isCurrent:c] && other.connections.firstObject.favorite);
    assert([other connectionForHost:spare].detail422 && ![other connectionForHost:office].detail422);
    assert([[c copy] detail422]);
    assert([other isCurrent:a] && [other isCurrent:b]);
    PRConnection *edit=[b copy];
    edit.name=@"Офис";
    edit.mode=@"2560x1440";
    edit.mbps=40;
    edit.fps=15;
    edit.adaptive=NO;
    assert(![other save:edit replacing:b]);
    assert(![store isCurrent:b] && [store isCurrent:edit] && [store isCurrent:a]);
    assert([store save:b replacing:b] && ![store remove:b]);
    [store didConnect:edit.host];
    assert([store.connections.firstObject.host isEqual:office]);
    assert([store connectionForHost:spare].favorite);
    PRConnection *move=[edit copy];
    move.host=@"10.10.0.77";
    assert(![store save:move replacing:edit]);
    assert(![store connectionForHost:office] && [store isCurrent:move]);
    [store didConnect:office];
    assert(![store connectionForHost:office]);
    assert([store remove:move] && [store remove:a] && [store remove:c]);
    PRConnectionStore *again=[[PRConnectionStore alloc] initWithDefaults:defaults];
    [again importPairedHosts:@[office,home]];
    assert(again.connections.count==0);
    assert(![again save:a replacing:nil]);
    assert([again isCurrent:a]);
    NSArray *saved=[defaults arrayForKey:@"PrizmaConnections.v1"];
    NSSet *allowed=[NSSet setWithArray:@[@"Host",@"Name",@"Resolution",@"Rate",@"FPS",
                                        @"BaseOnly",@"HDMIAudio",@"Favorite",@"Detail422"]];
    assert(saved.count==1 && [[NSSet setWithArray:[saved.firstObject allKeys]] isEqual:allowed]);
    assert([saved.firstObject[@"Detail422"] isEqual:@NO]);
    [defaults setObject:@[NSNull.null.description,@{},
        @{@"Host":home,@"Rate":@"bad",@"Resolution":@123,@"HDMIAudio":@"bad",@"Detail422":@"1"},
        @{@"Host":home},@{@"Host":@"8.8.8.8"}] forKey:@"PrizmaConnections.v1"];
    assert(again.connections.count==1 && again.connections.firstObject.mbps==60 && !again.connections.firstObject.audio);
    assert(!again.connections.firstObject.detail422);
    [defaults removePersistentDomainForName:suite];
    PRConnectionStore *empty=[[PRConnectionStore alloc] initWithDefaults:defaults];
    assert(!empty.connections.count);
    assert(![empty save:a replacing:nil] && [empty remove:a]);
    assert(![empty save:b replacing:nil] && ![empty save:move replacing:b]);
    [empty importPairedHosts:@[home,office,spare]];
    assert(empty.connections.count==2 && [empty isCurrent:move] && [empty connectionForHost:spare]);
    assert(![empty connectionForHost:home] && ![empty connectionForHost:office]);
    [defaults removePersistentDomainForName:suite];
    puts("Saved connections OK: migration, offline CRUD, host validation, favorites, per-host settings, recent order and stale edits");
}
