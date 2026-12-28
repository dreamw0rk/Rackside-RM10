// SPDX-License-Identifier: GPL-3.0-or-later
// Run in the AppKit harness with the real sidebar and no network or input dispatch.
    {
        RNProfiles *prior=_profiles;
        NSString *suite=[@"local.mindw0rk.Prizma.sidebar." stringByAppendingString:NSUUID.UUID.UUIDString];
        NSUserDefaults *defaults=[[NSUserDefaults alloc] initWithSuiteName:suite];
        _profiles=[[RNProfiles alloc] initWithDefaults:defaults];
        [_sidebar reload:_profiles.connections];
        [self loadProfile];
        assert(!_host.stringValue.length && !_saveConnection.enabled);
        snapshotWorkspace(_window,30,NO);
        RNConnectionEditor *editor=[[RNConnectionEditor alloc] initWithConnection:nil address:@"10.0.0.8"];
        [[editor valueForKey:@"name"] setStringValue:@"Рабочий ПК"];
        [[editor valueForKey:@"favorite"] setState:NSControlStateValueOn];
        PRConnection *work=editor.draft;
        editor.alert.icon=[[NSImage alloc] initWithContentsOfFile:
            [NSProcessInfo.processInfo.environment[@"OUT"] stringByAppendingPathComponent:@"Prizma.iconset/icon_128x128.png"]];
        [editor.alert layout];
        snapshotWorkspace(editor.alert.window,33,NO);
        assert(work.favorite && [work.host isEqual:@"10.0.0.8"]);
        assert(![_profiles saveConnection:work replacing:nil]);
        PRConnection *lab=[[PRConnection alloc] initWithHost:@"192.168.10.23"];
        lab.name=@"Лаборатория";
        assert(![_profiles saveConnection:lab replacing:nil]);
        PRConnection *server=[[PRConnection alloc] initWithHost:@"172.16.0.4"];
        server.name=@"Серверная";
        assert(![_profiles saveConnection:server replacing:nil]);
        [_profiles didConnect:lab.host];
        [_sidebar reload:_profiles.connections];
        [self layout];
        [_window.contentView layoutSubtreeIfNeeded];
        NSView *list=[_sidebar valueForKey:@"list"];
        assert(list.subviews.count==5);
        NSView *first=list.subviews[1];
        NSButton *open=[first valueForKey:@"open"],*info=[first valueForKey:@"info"];
        assert([open.accessibilityLabel containsString:work.name] && [info.accessibilityLabel containsString:work.host]);
        assert(NSMaxX(open.frame)<=NSMinX(info.frame) && open.frame.size.width>100);
        testIntercept=YES;
        [info performClick:nil];
        assert(!testDestination && [_host.stringValue isEqual:work.host] && [_heading.stringValue isEqual:work.name]);
        assert(!_working && !_screen.forwarding && !_favorite.hidden && _saveConnection.hidden);
        [_window makeFirstResponder:nil];
        snapshotWorkspace(_window,31,NO);
        snapshotWorkspace(_window,32,YES);
        unsigned beforeDock=testShows;
        NSMenu *dock=[self applicationDockMenu:NSApp];
        assert(dock.numberOfItems==5);
        NSMenuItem *dockWork=[dock itemAtIndex:2];
        assert([dockWork.title containsString:work.host] && [self validateMenuItem:dockWork]);
        _working=YES;
        assert([self applicationDockMenu:NSApp].numberOfItems==1 && ![self validateMenuItem:dockWork]);
        [self openFromDock:dockWork];
        assert(testShows==beforeDock && !testDestination);
        _working=NO;
        [self openFromDock:dockWork];
        assert(testShows==beforeDock+1 && [testDestination isEqual:work.host]);
        testDestination=nil;
        testShows=beforeDock;
        testTunnel=YES;
        [self resolveProfile];
        assert(_profiles.active==RNVPN && [_host.stringValue isEqual:work.host] && _bitrate.selectedTag==30);
        testTunnel=NO;
        [self resolveProfile];
        [self editingEnabled:NO];
        [open performClick:nil];
        assert(!testDestination && !info.enabled);
        [self editingEnabled:YES];
        [open performClick:nil];
        assert([testDestination isEqual:work.host]);
        testDestination=nil;
        NSSearchField *search=[_sidebar valueForKey:@"search"];
        for (NSString *query in @[@"192.168.",@"лАбОрА",@"нет такого адреса"]) {
            search.stringValue=query;
            [_sidebar controlTextDidChange:[NSNotification notificationWithName:NSControlTextDidChangeNotification object:search]];
            assert(list.subviews.count==([query hasPrefix:@"нет"] ? 0 : 2));
            assert([_sidebar control:search textView:[NSTextView new] doCommandBySelector:@selector(insertNewline:)]);
            assert(!testDestination);
            if (list.subviews.count) {
                [[list.subviews[1] valueForKey:@"info"] performClick:nil];
                assert([_host.stringValue isEqual:lab.host] && !testDestination);
            }
        }
        search.stringValue=@"";
        [_sidebar controlTextDidChange:[NSNotification notificationWithName:NSControlTextDidChangeNotification object:search]];
        [_favorite performClick:nil];
        assert([_profiles connectionForHost:lab.host].favorite);
        [_favorite performClick:nil];
        assert(![_profiles connectionForHost:lab.host].favorite);
        [_bitrate selectItemWithTag:40]; [self optionsChanged:_bitrate];
        for (NSString *ip in @[work.host,lab.host]) {
            _host.stringValue=ip;
            [self controlTextDidChange:[NSNotification notificationWithName:NSControlTextDidChangeNotification object:_host]];
            assert(_bitrate.selectedTag==([ip isEqual:work.host] ? 60 : 40));
        }
        assert(!testDestination && !_working && !_screen.forwarding);
        PRConnection *renamed=[work copy];
        renamed.name=@"Редакция";
        assert(![_profiles saveConnection:renamed replacing:work]);
        [self openFromDock:dockWork];
        assert(!testDestination && [_status.stringValue containsString:@"изменилось"]);
        testShows=beforeDock;
        // Snapshots use the isolated sample contact, never the real host.
        [self connectionAction:RNInspectHost item:[_profiles connectionForHost:lab.host]];
        [_fps selectItemWithTag:120]; [self optionsChanged:_fps];
        [_bitrate selectItemWithTag:150]; [self optionsChanged:_bitrate];
        [_pacingPicker selectItemWithTag:RNCatchUp120];
        [self pickPacing:_pacingPicker];
        assert(!_optionsExpanded && _mode==RNCatchUp120 && [_compactSummary.stringValue containsString:@"Догоняющий"]);
        assert([_compactSummary.stringValue containsString:@"150"] && [_compactSummary.stringValue containsString:@"120"]);
        assert(_compactSummary.fittingSize.width<=NSWidth(_compactSummary.frame));
        assert(!testDestination && !_working && !_screen.forwarding);
        [_window makeFirstResponder:nil];
        snapshotWorkspace(_window,37,NO);
        #include "tests/DesignTests.inc"
        [self toggleHomeOptions:nil];
        assert(_pacingPicker.selectedTag==RNCatchUp120);
        snapshotWorkspace(_window,38,YES);
        [self toggleHomeOptions:nil];
        puts("Simple home, selected 120 FPS burst mode and persisted profile summary OK");
        puts("Dock opens the requested host exactly once, blocks while busy and rejects stale targets OK");
        testIntercept=NO;
        [_window makeFirstResponder:nil];
        [defaults removePersistentDomainForName:suite];
        _profiles=prior;
        [_sidebar reload:_profiles.connections];
        [self loadProfile];
        puts("Sidebar UI, one-click target, safe inspection, busy guard, tunnel, filter, favorite and manual IP OK");
    }
