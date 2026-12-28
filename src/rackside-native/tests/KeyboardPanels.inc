// SPDX-License-Identifier: GPL-3.0-or-later
// Never access the user's pasteboard or call real input actions in this fixture.
    assert(![self validateMenuItem:_pasteMenu] && _pasteMenu.keyEquivalentModifierMask==
        (NSEventModifierFlagCommand|NSEventModifierFlagShift));
    assert(_bindings.numberOfItems==11 && [_screen.shortcutRows isEqual:RNDefaultMap(RNAstraKeys)]);
    [self selectKeySet:[_bindings itemWithTag:RNCitrixKeys]];
    assert([_screen.shortcutRows isEqual:RNDefaultMap(RNCitrixKeys)]);
    [self selectKeySet:[_bindings itemWithTag:RNNoKeys]];
    assert(!_screen.shortcutRows.count && _bindings.numberOfItems==3);
    [self selectKeySet:[_bindings itemWithTag:RNAstraKeys]];
    void (^snapshot)(NSAlert *,int,BOOL)=^(NSAlert *a,int number,BOOL dark) {
        a.window.appearance=[NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
        a.icon=[[NSImage alloc] initWithContentsOfFile:[NSProcessInfo.processInfo.environment[@"OUT"]
              stringByAppendingPathComponent:@"Prizma.iconset/icon_128x128.png"]];
        [a layout];
        NSView *root=a.window.contentView;
        [root layoutSubtreeIfNeeded];
        NSBitmapImageRep *img=[root bitmapImageRepForCachingDisplayInRect:root.bounds];
        [root cacheDisplayInRect:root.bounds toBitmapImageRep:img];
        NSImage *canvas=[[NSImage alloc] initWithSize:root.bounds.size];
        [canvas lockFocus];
        [a.window.effectiveAppearance performAsCurrentDrawingAppearance:^{
            [NSColor.windowBackgroundColor setFill]; NSRectFill(root.bounds);
        }];
        NSImage *image=[[NSImage alloc] initWithSize:root.bounds.size]; [image addRepresentation:img];
        [image drawInRect:root.bounds fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1.0];
        [canvas unlockFocus];
        img=[NSBitmapImageRep imageRepWithData:canvas.TIFFRepresentation];
        [[img representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:
            [NSString stringWithFormat:@"ui-%d.png",number] atomically:YES];
    };
    RNShortcutEditor *editor=[[RNShortcutEditor alloc] initWithSettings:_profiles.settings profile:@"Дома"];
    NSAlert *settings=editor.alert;
    assert(settings.buttons.firstObject.enabled);
    NSMutableArray *sources=[NSMutableArray array];
    NSSegmentedControl *selector=nil;
    NSButton *reset=nil;
    for (NSControl *control in settings.accessoryView.subviews) {
        if ([control isKindOfClass:NSSegmentedControl.class]) selector=(id)control;
        if ([control isKindOfClass:NSPopUpButton.class] && [(NSPopUpButton *)control numberOfItems]==RNSourceKeys().count)
            [sources addObject:control];
        if ([control isKindOfClass:NSButton.class] && [[(NSButton *)control title] isEqual:@"Сбросить набор"]) reset=(id)control;
    }
    assert(selector && reset && sources.count==6);
    NSPopUpButton *source=sources[0];
    [source selectItemWithTag:'T'];
    [source sendAction:source.action to:source.target];
    assert(!settings.buttons.firstObject.enabled);
    [source selectItemWithTag:'J'];
    [source sendAction:source.action to:source.target];
    assert(settings.buttons.firstObject.enabled);
    selector.selectedSegment=RNCitrixKeys;
    [selector sendAction:selector.action to:selector.target];
    assert([editor.preferences[@"AstraKeys"][0][0] intValue]=='J');
    assert([editor.preferences[@"CitrixKeys"] isEqual:RNDefaultMap(RNCitrixKeys)]);
    snapshot(settings,9,YES);
    [_profiles update:editor.preferences];
    _profiles=[[RNProfiles alloc] initWithDefaults:[NSUserDefaults rnTestDefaults]];
    [self loadProfile];
    assert([_screen.shortcutRows isEqual:RNDefaultMap(RNCitrixKeys)]);
    [self changeProfile:[_profileMenu itemWithTag:RNVPN]];
    assert([_screen.shortcutRows isEqual:RNDefaultMap(RNAstraKeys)]);
    [self changeProfile:[_profileMenu itemWithTag:RNHome]];
    [self selectKeySet:[_bindings itemWithTag:RNAstraKeys]];
    assert([_screen.shortcutRows[0][0] intValue]=='J');
    selector.selectedSegment=RNAstraKeys;
    [selector sendAction:selector.action to:selector.target];
    [reset sendAction:reset.action to:reset.target];
    assert([editor.preferences[@"AstraKeys"] isEqual:RNDefaultMap(RNAstraKeys)]);
    [_profiles update:editor.preferences]; [self loadProfile];
    [self setAutomaticSelection:YES];
    NSString *fixture=@"Пример 1\nTest";
    RNTypingDialog *entry=[[RNTypingDialog alloc] initWithText:fixture host:@"192.168.1.36" settings:@{}];
    assert(!entry.alert.buttons.firstObject.enabled && !entry.plan.count && entry.plan.problem);
    assert([entry.preferences[@"TypingRate"] integerValue]==25);
    NSPopUpButton *method=nil;
    NSButton *enter=nil,*fastOption=nil;
    for (NSControl *control in entry.alert.accessoryView.subviews) {
        if ([control isKindOfClass:NSPopUpButton.class] && [(NSPopUpButton *)control numberOfItems]==5) method=(id)control;
        else if ([control isKindOfClass:NSButton.class] && ![control isKindOfClass:NSPopUpButton.class]) {
            if ([[(NSButton *)control title] containsString:@"⌘V"]) fastOption=(id)control;
            else enter=(id)control;
        }
    }
    assert(method && enter.enabled && !enter.state && fastOption && !fastOption.state);
    fastOption.state=YES;
    assert([entry.preferences[@"QuickPaste"] boolValue]);
    [method selectItemWithTag:RNWinSpace];
    [method sendAction:method.action to:method.target];
    assert(entry.alert.buttons.firstObject.enabled && entry.plan.switches==2);
    assert(![entry.preferences.description containsString:@"Пример"]);
    snapshot(entry.alert,8,NO);
    enter.state=YES;
    [enter sendAction:enter.action to:enter.target];
    assert([entry.plan step:9].chord.vk==13);
    RNTypingDialog *again=[[RNTypingDialog alloc] initWithText:fixture host:@"192.168.1.36" settings:entry.preferences];
    assert([again.plan step:9].chord.vk==32);
    puts("Text confirmation, Enter opt-in, shortcut editor, duplicate validation, reset and isolated profile reload OK");
    RNTypingDialog *unknown=[[RNTypingDialog alloc] initWithText:@"Hello" host:@"192.168.1.36"
        settings:@{@"ConfirmLayout":@YES,@"TypingRussian":@YES,@"TypingMethod":@(RNWinSpace)}];
    NSPopUpButton *language=[unknown valueForKey:@"layout"];
    assert(!unknown.plan && !unknown.alert.buttons.firstObject.enabled && language.selectedTag==-1);
    snapshot(unknown.alert,29,NO);
    [language selectItemWithTag:0];
    [language sendAction:language.action to:language.target];
    assert(unknown.alert.buttons.firstObject.enabled && unknown.plan.count && !unknown.plan.switches);
    assert(!unknown.preferences[@"ConfirmLayout"] && ![unknown.preferences[@"TypingRussian"] boolValue]);
    [self markLayout:[_languageMenu itemWithTag:10]];
    testBoard=[RNTestBoard new];
    _video=(id)[NSObject new];
    _transportReady=YES;
    _screen.forwarding=NO;
    [self pasteFromMac:nil];
    assert(!testReads && !testPlans);
    for (testPaste=0;testPaste<=5;testPaste++) {
        _video=(id)[NSObject new];
        _screen.forwarding=YES;
        assert([self validateMenuItem:_pasteMenu]);
        assert(testReads==testPaste);
        [self pasteFromMac:_pasteMenu];
        assert(testPlans==(testPaste>0));
    }
    assert(testReads==6 && testPlans==1);
    assert(![_profiles.settings.description containsString:@"Abcd"]);
    _video=(id)[NSObject new];
    _screen.forwarding=YES;
    [self markLayout:[_languageMenu itemWithTag:10]];
    [self setLayoutMethod:[_languageMenu itemWithTag:RNAltShift]];
    [self changeLanguage:nil];
    assert(languageRequests==1 && lastLayout.vk==0xa0 && lastLayout.modifiers==MODIFIER_ALT);
    assert([_languageButton.title isEqual:@"RU"]);
    [self sessionPreference:_followMac];
    [self followLanguage:@"ru"];
    [self followLanguage:@"en"];
    [self followLanguage:@"en"];
    assert(languageRequests==2 && [_languageButton.title isEqual:@"EN"]);
    [self followLanguage:@"zh-Hans"];
    [self followLanguage:@"ru-RU"]; // first known source after unsupported language
    [self followLanguage:@"ru"];
    [self followLanguage:@"en_US"];
    assert(languageRequests==2 && [_languageButton.title isEqual:@"EN"]);
    _screen.agentHasPointer=YES;
    [self followLanguage:@"ru"];
    _screen.agentHasPointer=NO;
    assert(languageRequests==2);
    [self followLanguage:@"en-US"];
    [self windowDidResignKey:[NSNotification notificationWithName:NSWindowDidResignKeyNotification object:_window]];
    [self followLanguage:@"ru"];
    assert(languageRequests==2 && [_languageButton.title isEqual:@"EN"]);
    [self sessionPreference:_followMac];
    [self sessionPreference:_quickPaste];
    assert(_screen.requestQuickPaste);
    testPaste=0;
    _screen.requestQuickPaste();
    assert(testReads==7 && testPlans==2);
    testBoard.value=@"AB\nC";
    _screen.requestQuickPaste();
    testBoard.value=@"Abcd";
    testBoard.types=@[@"org.nspasteboard.ConcealedType"];
    _screen.requestQuickPaste();
    assert(testPlans==2 && testReads==9);
    testBoard.types=nil;
    _screen.layoutUncertain();
    _screen.requestQuickPaste();
    assert(testPlans==2 && testReads==10 && [_languageButton.title containsString:@"?"]);
    [self markLayout:[_languageMenu itemWithTag:10]];
    _screen.forwarding=NO;
    _screen.requestQuickPaste();
    [self changeLanguage:nil];
    assert(testReads==10 && languageRequests==2 && testPlans==2);
    [self sessionPreference:_quickPaste];
    [self setLayoutMethod:[_languageMenu itemWithTag:RNWinSpace]];
    _video=nil;
    _transportReady=_screen.forwarding=NO;
    puts("Language selection, Mac changes, manual resync, quick paste, protected and multiline text, focus and no-HID guards OK");
    testBoard=nil;
    puts("Synthetic paste command, view-only, cancel, changed clipboard, session, input and focus guards OK");
