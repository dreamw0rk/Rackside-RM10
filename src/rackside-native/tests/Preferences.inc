// SPDX-License-Identifier: GPL-3.0-or-later
// AppKit only, isolated defaults, private pasteboard and simulated peers.
    {
        assert([_settingsItem.keyEquivalent isEqual:@","] && _settingsItem.target==self);
        assert([self validateMenuItem:_settingsAgentItem]);
        PZPreferences *prefs=[self preferencesController];
        assert(prefs && prefs.selectedPane==PZAgentPane && !_agent && !_inSession);
        assert(!prefs.window.isVisible);
        NSPasteboard *board=[prefs valueForKey:@"board"];
        assert(board && ![board.name isEqual:NSPasteboardNameGeneral]);
        PZButton *copy=[prefs valueForKey:@"copy"];
        NSSegmentedControl *client=[prefs valueForKey:@"client"];
        assert(client.selectedSegment==0 && copy.enabled);
        NSInteger original=board.changeCount;
        NSString *testHelper=[prefs valueForKey:@"helper"];
        assert([[NSFileManager defaultManager] isExecutableFileAtPath:testHelper]);
        assert([testHelper hasSuffix:@"/Contents/Helpers/prizma-mcp"]);
        assert(!PZAgentRegistration(@"../prizma-mcp",NO));
        assert(!PZAgentRegistration(@"/tmp/p\nq/prizma-mcp",YES));
        assert([PZAgentRegistration(@"/tmp/Tom's Folder/$name/prizma-mcp",NO)
            isEqual:@"codex mcp add prizma -- '/tmp/Tom'\\''s Folder/$name/prizma-mcp'"]);
        snapshotWorkspace(prefs.window,41,NO);
        snapshotWorkspace(prefs.window,42,YES);
        assert(board.changeCount==original);
        [copy performClick:nil];
        NSString *line=[board stringForType:NSPasteboardTypeString];
        assert([line isEqual:PZAgentRegistration(testHelper,NO)] && [line hasPrefix:@"codex mcp add prizma -- "]);
        client.selectedSegment=1;
        [client sendAction:client.action to:client.target];
        assert([[board stringForType:NSPasteboardTypeString] isEqual:line]);
        snapshotWorkspace(prefs.window,43,NO);
        [copy performClick:nil];
        line=[board stringForType:NSPasteboardTypeString];
        assert([line isEqual:PZAgentRegistration(testHelper,YES)]);
        assert([line hasPrefix:@"claude mcp add --transport stdio --scope local prizma -- "]);
        assert(!_agent && !_inSession && !_screen.forwarding && !testDestination);
        client.selectedSegment=0;[client sendAction:client.action to:client.target];
        [prefs updateProfile:@"Дома" state:PZAgentWaiting paused:NO];
        assert([[[prefs valueForKey:@"stateLabel"] stringValue] isEqual:@"Ожидание"]);
        [prefs updateProfile:@"Дома" state:PZAgentControl paused:YES];
        assert([[[prefs valueForKey:@"stateLabel"] stringValue] isEqual:@"Пауза"]);
        [self syncPreferences];
        for (int i=0;i<3;i++) {
            [prefs selectPane:i];assert((int)prefs.selectedPane==i);
            NSArray *controls=[prefs valueForKey:@"controls"];
            assert(controls.count>=5);
            for (NSControl *c in controls) {
                assert(c.accessibilityLabel.length && c.enabled);
                if ([c isKindOfClass:NSPopUpButton.class]) assert([(NSPopUpButton *)c numberOfItems]>=3);
                else assert([c isKindOfClass:NSSwitch.class]);
            }
            snapshotWorkspace(prefs.window,44+i,i==1);
            if (i==PZInputPane) {
                NSSwitch *fast=controls[1];
                BOOL start=_screen.fastPointer;
                fast.state=!start;[fast sendAction:fast.action to:fast.target];
                assert(_screen.fastPointer!=start && _fastPointerItem.state!=start && fast.state!=start);
                fast.state=start;[fast sendAction:fast.action to:fast.target];
                assert(_screen.fastPointer==start && _fastPointerItem.state==start && fast.state==start);
            } else if (i==PZImagePane) {
                NSPopUpButton *picker=controls[1];
                NSInteger prior=picker.indexOfSelectedItem;
                [picker selectItemAtIndex:prior==1?0:1];[picker sendAction:picker.action to:picker.target];
                assert(_sharpness==(prior==1?0:25));
                [picker selectItemAtIndex:prior];[picker sendAction:picker.action to:picker.target];
                assert((int)_sharpness==prior*25);
            }
        }
        [prefs selectPane:PZAgentPane];
        assert([[[prefs valueForKey:@"stateLabel"] stringValue] isEqual:@"Выключен"]);
        assert(![prefs.window isVisible] && !_agent && !_inSession && !testDestination);
        for(int control=0;control<=1;control++) {
            PZGrantPanel *sheet=[[PZGrantPanel alloc] initWithHost:@"Лаборатория" code:@"7E4A92" control:control];
            assert(sheet && !sheet.visible && !sheet.defaultButtonCell);
            NSButton *yes=nil,*deny=nil;
            for (NSView *v in sheet.contentView.subviews) {
                if ([v.identifier isEqual:@"mcp.approve"]) yes=(NSButton *)v;
                if ([v.identifier isEqual:@"mcp.deny"]) deny=(NSButton *)v;
            }
            assert(yes && deny && !yes.keyEquivalent.length && [deny.keyEquivalent isEqual:@"\e"]);
            assert([yes.title isEqual:control?@"Разрешить управление":@"Разрешить просмотр"]);
            assert(sheet.initialFirstResponder==deny);
            snapshotWorkspace(sheet,47+control*2,NO);snapshotWorkspace(sheet,48+control*2,YES);
        }
        assert(![[PZGrantPanel alloc] initWithHost:@"Test" code:@"12" control:NO]);
        [board releaseGlobally];
        puts("Native preferences, isolated registration copy, profile actions and explicit grant buttons OK");
    }
