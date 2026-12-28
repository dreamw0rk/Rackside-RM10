// SPDX-License-Identifier: GPL-3.0-or-later
    {
        void (^snapshotWorkspace)(NSWindow *,int,BOOL)=^(NSWindow *window,int n,BOOL dark) {
            window.appearance=[NSAppearance appearanceNamed:dark?NSAppearanceNameDarkAqua:NSAppearanceNameAqua];
            NSView *v=window.contentView;
            [v layoutSubtreeIfNeeded];
            NSBitmapImageRep *rep=[v bitmapImageRepForCachingDisplayInRect:v.bounds];
            [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
            NSImage *img=[[NSImage alloc] initWithSize:v.bounds.size];
            [img lockFocus];
            [window.effectiveAppearance performAsCurrentDrawingAppearance:^{
                [NSColor.windowBackgroundColor setFill]; NSRectFill(v.bounds);
            }];
            NSImage *layer=[[NSImage alloc] initWithSize:v.bounds.size];
            [layer addRepresentation:rep];
            [layer drawInRect:v.bounds];
            [img unlockFocus];
            rep=[NSBitmapImageRep imageRepWithData:img.TIFFRepresentation];
            [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:
                [NSString stringWithFormat:@"ui-%d.png",n] atomically:YES];
        };
        #include "tests/ConnectionSidebar.inc"
        #include "tests/Preferences.inc"
        NSArray<NSMenuItem *> *commands=[self commandsForWindow];
        assert(_agentItem && ![self validateMenuItem:_agentItem]);
        [self agentAccess:nil];
        assert(!_agent && _agentBadge.hidden && !_fastMotionItem.state);
        [self sessionPreference:_fastMotionItem];
        [self loadProfile];
        assert(_fastMotionItem.state && [_profiles boolForKey:@"FastMotion"]);
        [self sessionPreference:_fastMotionItem];
        assert(!_fastMotionItem.state);
        assert(![commands containsObject:_pasteMenu] && [commands containsObject:_betterChroma]);
        CAMetalLayer *surface=(CAMetalLayer *)_screen.layer;
        assert(surface && _window.displaysWhenScreenProfileChanges);
        assert(_sourceColor==RNDesktopSDR && CFEqual(CGColorSpaceGetName(surface.colorspace),kCGColorSpaceSRGB));
        for (NSInteger tag=2;tag>=0;--tag) {
            NSMenuItem *choice=nil;
            for (NSMenuItem *i in commands) if (i.action==@selector(sourceColor:) && i.tag==tag) choice=i;
            assert(choice);
            [self sourceColor:choice];
            [self loadProfile];
            [self windowDidChangeScreenProfile:[NSNotification notificationWithName:NSWindowDidChangeScreenProfileNotification object:_window]];
            assert(choice.state && _sourceColor==tag);
            if (tag==2) assert(!surface.colorspace);
            else assert(CFEqual(CGColorSpaceGetName(surface.colorspace),tag?kCGColorSpaceITUR_709:kCGColorSpaceSRGB));
        }
        printf("ICC three source modes, reload and screen notification OK\n");
        RNPalette *palette=[[RNPalette alloc] initWithItems:commands];
        NSSearchField *search=[palette valueForKey:@"search"];
        NSTableView *table=[palette valueForKey:@"table"];
        assert(table.numberOfRows>12);
        [palette control:search textView:[NSTextView new] doCommandBySelector:@selector(moveDown:)];
        assert(table.selectedRow==1);
        snapshotWorkspace(palette.panel,21,NO);
        for (NSString *text in @[@"Chroma",@"MetalFX",@"пИксЕль",@"абракадабра",@"резкость"]) {
            search.stringValue=text;
            [palette controlTextDidChange:[NSNotification notificationWithName:NSControlTextDidChangeNotification object:search]];
            if ([text isEqual:@"абракадабра"]) assert(!table.numberOfRows);
            else if ([text isEqual:@"MetalFX"]) assert(table.numberOfRows==3);
            else if ([text isEqual:@"резкость"]) assert(table.numberOfRows>=3);
            else assert(table.numberOfRows==1);
        }
        snapshotWorkspace(palette.panel,22,YES);
        NSMenuItem *scale=nil,*fit=nil,*sharp=nil,*flat=nil;
        for (NSMenuItem *i in commands) {
            if (i.action==@selector(scaleImage:) && i.tag==1) scale=i;
            if (i.action==@selector(scaleImage:) && !i.tag) fit=i;
            if (i.action==@selector(sharpenImage:) && i.tag==50) sharp=i;
            if (i.action==@selector(sharpenImage:) && !i.tag) flat=i;
        }
        assert(scale && fit && sharp && flat);
        NSMenuItem *uhd=nil;
        for (NSMenuItem *i in commands) if (i.action==@selector(scaleImage:) && i.tag==3) uhd=i;
        assert(uhd);
        [self scaleImage:uhd]; [self loadProfile]; assert(_scaleMode==RNUltraHD);
        [self scaleImage:scale]; [self sharpenImage:sharp];
        [self sessionPreference:_betterChroma];
        [self loadProfile];
        assert(_betterChroma.state && _scaleMode==1 && _sharpness==50);
        assert([commands containsObject:_textColor] && !_textColor.state);
        BOOL detailBefore=_detail422.state;
        [self sessionPreference:_textColor];
        [self loadProfile];
        assert(_textColor.state && !_betterChroma.state && [_profiles boolForKey:@"BetterChroma"]);
        assert(_detail422.state==detailBefore && _scaleMode==1 && _sharpness==50);
        [self sessionPreference:_textColor];
        assert(!_textColor.state && _betterChroma.state);
        [self sessionPreference:_textColor];
        [self sessionPreference:_betterChroma];
        [self loadProfile];
        assert(!_textColor.state && _betterChroma.state && ![_profiles boolForKey:@"TextColor"]);
        puts("Text colour opt-in, restore, exclusivity and unchanged source preferences OK");
        [self scaleImage:fit]; [self sharpenImage:flat];
        [self sessionPreference:_betterChroma];
        NSPanel *w=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,720,550) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        w.contentView=_history;
        for (int i=0;i<=400;i++) {
            if (i>300 && i<307) continue;
            double a=sin(i*.08),spike=i%51<4?1:0;
            RNFlowSummary flow={.intervals=60};
            if (i%51==1) {
                flow.count=1;
                flow.longest=(RNFrameGap){.interval=71257,.input=8487,.received=10780,.decoded=10670,.afterGPU=72257};
            }
            [_history append:(RNSample){i,{15+2*a+24*spike,4+a+8*spike,2*spike,
                1.5+.2*a,.4+.12*a,5+a+9*spike,60-3*spike,60-3*spike,12+a*7+spike},flow}];
        }
        _history.status=@"Авто · цель 50,0 из 60,0 Мбит/с";
        snapshotWorkspace(w,23,NO); snapshotWorkspace(w,24,YES);
        assert([_history.accessibilityLabel containsString:@"6 пауз"] &&
            [_history.accessibilityLabel containsString:@"Вход 8.5 мс"]);
        assert([RNGapText((RNFrameGap){.interval=60000}) containsString:@"Вход —"]);
        // Select the notch for t=358, slightly to the right of its center.
        double plotW=(720.-56)/3.,plotH=(550.-112)/3.;
        NSPoint marker=NSMakePoint(16+plotW+12+13+(plotW-26)*(1.-42./300.)+1.3,
                                   47+2*(plotH+12)+plotH-6);
        [_history setValue:[NSValue valueWithPoint:marker] forKey:@"cursor"];
        [_history setValue:@YES forKey:@"hover"];
        snapshotWorkspace(w,25,YES);
        assert([_history.accessibilityLabel containsString:@"1 пауза за секунду"]);
        [_history setValue:@NO forKey:@"hover"];
        w.contentView=nil; [_history reset];
        puts("Palette search, keyboard selection, image preferences and 300-second history OK");
    }
