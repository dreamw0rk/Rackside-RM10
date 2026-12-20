"""Snapshot the actual form in an isolated defaults suite, with simulated data and no visible window."""
from pathlib import Path
import sys
d=Path(sys.argv[1])
s=Path("App.m").read_text().replace('[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular]', '[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory]').replace('[_window makeKeyAndOrderFront:nil];','[_window displayIfNeeded];')
# Use a hidden status item, with no activation or screen capture.
a=s.index('- (void)showPrizma:(id)sender {')
b=s.index('- (void)startFromMenu:',a)
s=s[:a]+'- (void)showPrizma:(id)sender { testShows++; }\n'+s[b:]
s=s.replace('        _statusItem.menu=_quickMenu;', '        _statusItem.visible=NO; _statusItem.menu=_quickMenu;')
s=s.replace('RNPathForHost(', 'testPath(').replace('[self externalAvailable]', 'testExternal')
s=s.replace('@interface App : NSObject','''static BOOL testTunnel,testExternal,testUnknown,testIntercept;
static NSString *testDestination;
static unsigned testShows;
static NSString *testTunnelHost;
static RNPathKind testPath(NSString *host,NSString **device) {
    if (testUnknown || !host.length) return RNPathUnknown;
    BOOL tunnel=testTunnel && (!testTunnelHost || [host isEqual:testTunnelHost]);
    *device=tunnel ? @"utun4" : @"en0";
    return tunnel ? RNPathTunnel : RNPathLocal;
}
@interface App : NSObject''')
s=s.replace('    [NSApp activate];','''    [_window makeFirstResponder:nil];
    // WORKSPACE_TESTS
    // KEYBOARD_TESTS
    // QUICK_TESTS
    // PROFILE_TESTS
    [_window makeFirstResponder:nil];
    _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua];
    NSView *root=_window.contentView;
    assert([self.resolution isEqual:@"auto"] && _fps.selectedTag==60 && _bitrate.selectedTag==60);
    assert(![self validateMenuItem:[_inputMenu itemWithTag:RNTaskSwitch]]);
    assert(!_macMenu.state && !_screen.macShortcuts);
    [self sessionPreference:_macMenu];
    assert(_screen.macShortcuts && [_profiles boolForKey:@"MacShortcuts"]);
    [self scrollSpeed:[_scrollMenu itemWithTag:150]];
    assert(_screen.scrollPercent==150);
    [self sessionPreference:_scrollMenu.itemArray.lastObject];
    assert(_screen.noMomentum);
    [self applyInputPreferences];
    assert(_screen.macShortcuts && _screen.noMomentum && _screen.scrollPercent==150);
    [self menuNeedsUpdate:_displayMenu];
    assert(_displayMenu.numberOfItems>=5 && _displayButton.title.length>0);
    NSMenuItem *primary=[_displayMenu itemAtIndex:2];
    assert(RNFindDisplay(primary.representedObject));
    [self chooseDisplay:primary];
    assert([primary.representedObject isEqual:[_profiles stringForKey:@"SessionDisplay"]]);
    assert(!_inSession && !_transportReady);
    [_resolution selectItemWithTag:6];
    [self optionsChanged:_resolution];
    assert([[_profiles stringForKey:@"HDMIMode"] isEqual:@"display"]);
    assert([self.resolution isEqual:RNMatchDisplay(RNDisplayPixels(RNFindDisplay(primary.representedObject)))]);
    [_profiles update:@{@"SessionDisplay":@"missing-screen"}];
    assert([self.resolution isEqual:@"auto"]);
    [_detail selectItemWithTag:422];
    [_resolution selectItemWithTag:5];
    [self optionsChanged:_resolution];
    assert([self.resolution isEqual:@"3440x1440"] && ![_detail.menu itemWithTag:422].enabled);
    assert(_detail.selectedTag==0 && [_hint.stringValue containsString:@"40 Гц"]);
    [_resolution selectItemWithTag:0];
    [self optionsChanged:_resolution];
    [self displayLabel];
    assert([_displayButton.title isEqual:@"Дисплей недоступен"]);
    [self menuNeedsUpdate:_displayMenu];
    [self chooseDisplay:[_displayMenu itemAtIndex:0]];
    assert([_displayButton.title isEqual:@"Текущий дисплей"]);
    NSRect left=NSMakeRect(-1512,23,1512,940);
    NSRect other=RNFitWindow(NSMakeRect(0,0,1700,1200),left);
    assert(NSEqualRects(other,left));
    NSRect portrait=NSMakeRect(1728,-300,1080,1920);
    assert(NSContainsRect(portrait,RNFitWindow(NSMakeRect(-900,0,932,736),portrait)));
    NSLog(@"VDI preferences, %lu displays, selection, disconnect fallback and placement OK",
        (unsigned long)NSScreen.screens.count);
    for(int mode=-2;mode<6;mode++) {
        if (mode<0) {
            [self changeProfile:[_profileMenu itemWithTag:mode==-2 ? RNExternal : RNVPN]];
            if (mode==-1) {
                testTunnelHost=@"10.0.0.11";
                testTunnel=YES;
                [self toggleAutomatic:_quickAuto];
                assert(_profiles.active==RNVPN && [_subtitle.stringValue containsString:@"utun4"]);
                assert(![_hint.stringValue containsString:@"Подключите VPN"]);
                testTunnelHost=nil;
                testTunnel=NO;
                [_resolution selectItemWithTag:0];
                [self optionsChanged:_resolution];
                assert([self.resolution isEqual:@"auto"] && [_hint.stringValue containsString:@"VPN"]);
                [_preset selectItemWithTag:2]; [self optionsChanged:_preset];
                _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
            }
        } else if (mode==0) {
            [self changeProfile:[_profileMenu itemWithTag:RNHome]];
            [self toggleAutomatic:_autoMenu];
            _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua];
        }
        if(mode==1) {
            [_window setContentSize:NSMakeSize(780,536)];
            _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
            [_resolution selectItemAtIndex:4];
            [_preset selectItemWithTag:3];
            [self optionsChanged:_preset];
            assert(_detail.enabled && _fps.selectedTag==30 && _bitrate.selectedTag==10);
            assert([_detail.menu itemWithTag:444].enabled && [_detail.menu itemWithTag:422].enabled);
            [_detail selectItemWithTag:444];
            [self optionsChanged:_detail];
            assert(_detail.selectedTag==444 && !_resolution.enabled && _resolution.indexOfSelectedItem==7);
        } else if(mode==2) {
            _screen.videoSize=CGSizeMake(1920,1080);
            _rgbSession=_inSession=_transportReady=YES;
            assert(![self validateMenuItem:vpn]);
            [self changeProfile:vpn];
            assert(_profiles.active==RNHome);
            [self updateMode];
            assert(_hudAdaptive.selectedTag==444 && [_hudAdaptive.menu itemWithTag:422].enabled);
            [_hudAdaptive selectItemWithTag:420]; [self optionsChanged:_hudAdaptive];
            assert(_detail.selectedTag==420 && !atomic_load(&adaptive));
            [self toggle:_menuMode]; assert(_detail.selectedTag==444 && atomic_load(&adaptive));
            [self updateMode];
            _stats.stringValue=@"1920 × 1080   30.0 FPS   10.3 Мбит/с";
            _adaptive.title=@"4:2:0";
        } else if(mode==3) {
            _rgbSession=NO;
            _screen.videoSize=CGSizeMake(2304,1440);
            [self updateMode];
            assert(_hudAdaptive.selectedTag==420 && [_hudAdaptive.menu itemWithTag:444].enabled);
            [_hudAdaptive selectItemWithTag:422]; [self optionsChanged:_hudAdaptive];
            assert(_detail.selectedTag==422);
            [_liveFPS selectItemWithTag:60]; [self optionsChanged:_liveFPS];
            assert(_fps.selectedTag==60);
            _stats.stringValue=@"2304 × 1440   59.9 FPS   54.9 Мбит/с";
            _adaptive.title=@"4:2:2 · 100%";
        } else if(mode==4) {
            [self updateMode];
            [self panel:nil];
            assert(!_hud.hidden && _hudAdaptive.enabled && _hudAdaptive.selectedTag==422);
            [_hudRateLimit selectItemWithTag:40]; [self optionsChanged:_hudRateLimit];
            assert(_bitrate.selectedTag==40);
            [self input:_menuInput];
            assert(!_screen.forwarding && _viewOnly.state);
            [_hudLimit selectItemWithTag:20]; [self optionsChanged:_hudLimit];
            assert(_fps.selectedTag==20 && _liveFPS.selectedTag==20);
            [_hudLimit selectItemWithTag:60]; [self optionsChanged:_hudLimit];
            _hudSource.stringValue=@"RM10 HDMI   ·   2304 × 1440";
            _hudColor.stringValue=@"60 Мбит/с  ·  4:2:2 · 100%";
            _hudFPS.stringValue=@"59.9 FPS";
            _hudRate.stringValue=@"54.9 Мбит/с";
            _hudRTT.stringValue=@"3 мс";
            _hudTime.stringValue=@"4.5 мс";
            _pipeline[0].stringValue=@"мс · p50/p95     RM10 13.2/14.8     Сборка пакетов 0.3/0.6";
            _pipeline[1].stringValue=@"Декодер 1.9/2.3     Очередь Metal 0.1/0.2     GPU 0.4/0.6";
            _pipeline[2].stringValue=@"Приём → GPU 2.4/3.2    Приём → показ 4.5/11.3    Разброс RTT 1 мс";
            _pipeline[3].stringValue=@"Вход 59.9 FPS    Пропуски 0    Паузы >25 мс 1    Автокачество";
        } else if(mode==5) {
            [self panel:nil];
            assert(_hud.hidden);
            [self finish:@""];
            [_window makeFirstResponder:nil];
            [_preset selectItemWithTag:2]; [_resolution selectItemAtIndex:1];
            [self optionsChanged:_preset];
            assert(_fps.selectedTag==60 && _bitrate.selectedTag==30 && _detail.enabled);
        }
        [self layout];
        [root layoutSubtreeIfNeeded];
        NSBitmapImageRep *img=[root bitmapImageRepForCachingDisplayInRect:root.bounds];
        [root cacheDisplayInRect:root.bounds toBitmapImageRep:img];
        NSImage *canvas=[[NSImage alloc] initWithSize:root.bounds.size];
        [canvas lockFocus];
        [_window.effectiveAppearance performAsCurrentDrawingAppearance:^{
            [self->_window.backgroundColor setFill]; NSRectFill(root.bounds);
        }];
        NSImage *image=[[NSImage alloc] initWithSize:root.bounds.size]; [image addRepresentation:img];
        [image drawInRect:root.bounds fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:1.0];
        [canvas unlockFocus];
        img=[NSBitmapImageRep imageRepWithData:canvas.TIFFRepresentation];
        [[img representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:
            [NSString stringWithFormat:@"ui-%d.png",mode] atomically:YES];
    }
    // Exercise the actual HUD action in both directions, without a
    // network launch, preferences outside our suite or a visible modal.
    _inSession=_transportReady=YES;
    _screen.videoSize=CGSizeMake(2304,1440);
    [self updateMode];
    [_hudAdaptive selectItemWithTag:445]; [self optionsChanged:_hudAdaptive];
    assert(_reconnect && _rgbApproved && !_transportReady && _detail.selectedTag==445);
    _reconnect=_rgbApproved=NO;
    _transportReady=_rgbSession=YES;
    [self updateMode];
    assert(_hudAdaptive.selectedTag==445 && _adaptive.state);
    [_hudAdaptive selectItemWithTag:444]; [self optionsChanged:_hudAdaptive];
    assert(_reconnect && _rgbApproved && !_transportReady && _detail.selectedTag==444);
    _reconnect=_rgbApproved=NO;
    _transportReady=_rgbSession=YES;
    _screen.videoSize=CGSizeMake(1920,1080);
    [self updateMode];
    [_hudAdaptive selectItemWithTag:422]; [self optionsChanged:_hudAdaptive];
    assert(_reconnect && !_rgbApproved && !_transportReady && _detail.selectedTag==422);
    _reconnect=_cancelled=NO;
    _working=_inSession=_transportReady=_didConnect=YES;
    _input.state=YES;
    [self input:_input];
    assert(_screen.forwarding && _recoveryMenu.state && !_audioMenu.state);
    [self powerChange:[NSNotification notificationWithName:NSWorkspaceWillSleepNotification object:nil]];
    assert(_sleeping && !_screen.forwarding && !_transportReady);
    assert([self queueRecovery] && _recovering && _retryDue && _viewOnly.state);
    assert(![_profiles boolForKey:@"ViewOnly"]);
    _retryDue=1;
    [self refresh:nil];
    assert(_retryDue==1);
    [self disconnect:nil];
    assert(!_working && !_recovering && !_retryDue && !_viewOnly.state && !_screen.forwarding);
    assert(![self queueRecovery]);
    [self powerChange:[NSNotification notificationWithName:NSWorkspaceDidWakeNotification object:nil]];
    assert(!_sleeping);
    _fullscreen.state=NO;
    [_resolution selectItemAtIndex:0];
    [_detail selectItemWithTag:RNChromaAuto];
    [_bitrate selectItemWithTag:60];
    [self optionsChanged:_detail];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC),dispatch_get_main_queue(),^{ abort(); });
    rnExercising=YES;
    // Exercise both directions including a synthetic asynchronous Space exit.
    fixtureLeft=[DisplayFixture new]; fixtureRight=[DisplayFixture new];
    fixtureLeft.visibleFrame=left; fixtureRight.visibleFrame=portrait;
    fixtureLeft.localizedName=@"left"; fixtureRight.localizedName=@"right";
    WindowFixture *window=[WindowFixture new];
    window.frame=NSMakeRect(1800,0,900,600); window.screen=(id)fixtureRight;
    App *controller=[App new];
    controller->_profiles=_profiles;
    controller->_window=(id)window;
    controller->_inSession=controller->_transportReady=YES;
    [controller nextDisplay:nil];
    assert(window.moves==1 && NSContainsRect(left,window.frame) && !window.switches);
    window.styleMask=NSWindowStyleMaskFullScreen;
    [controller nextDisplay:nil];
    assert(window.moves==1 && window.switches==1 && controller->_movingDisplay);
    [controller windowWillExitFullScreen:nil];
    [controller windowDidExitFullScreen:nil];
    dispatch_async(dispatch_get_main_queue(),^{
        assert(window.moves==2 && NSContainsRect(portrait,window.frame) && window.switches==2);
        assert(!controller->_movingDisplay && controller->_transportReady);
        assert([controller->_profiles stringForKey:@"SessionDisplay"].length);
        [controller->_profiles update:@{@"SessionDisplay":@""}];
        fixtureLeft=nil; fixtureRight=nil;
        puts("Two simulated displays, window and full-screen handoff OK");
    });
    [self menuNeedsUpdate:_quickMenu];
    assert(_automatic.state && _profiles.active==RNHome);
    assert([NSApp sendAction:_quickAction.action to:_quickAction.target from:_quickAction]);
    assert(_working && testShows==3);
    [self startFromMenu:_quickAction];
    assert(testShows==3);''')
s=s.replace("- (void)connect:(id)sender {", "- (void)connect:(id)sender { if (testIntercept) { testDestination=_host.stringValue; return; }")
s=s.replace('- (BOOL)confirmSwitch:(RNChroma)target {', '- (BOOL)confirmSwitch:(RNChroma)target { return YES; }\n- (BOOL)unusedSwitch:(RNChroma)target {')
assert '    [NSApp activate];' not in s and '// PROFILE_TESTS' in s
assert '[_window makeKeyAndOrderFront:nil];' not in s
s=s.replace('NSUserDefaults.standardUserDefaults','[NSUserDefaults rnTestDefaults]')
s=s.replace('@interface App : NSObject','''@implementation NSUserDefaults (RNTest)
+ (NSUserDefaults *)rnTestDefaults {
    static NSUserDefaults *d;
    if (!d) d=[[NSUserDefaults alloc] initWithSuiteName:@"local.mindw0rk.Prizma.test-ui-settings"];
    return d;
}
@end
@interface App : NSObject''')
s=s.replace('    NSMenu *main=', '''    [[NSUserDefaults rnTestDefaults] removePersistentDomainForName:@"local.mindw0rk.Prizma.test-ui-settings"];
    [[NSUserDefaults rnTestDefaults] setObject:@"192.168.1.36" forKey:@"Host"];
    [[NSUserDefaults rnTestDefaults] setInteger:60 forKey:@"VideoMbps"];
    [[NSUserDefaults rnTestDefaults] setObject:@{@"fixture":@"untouched"} forKey:@"PairedProfiles"];
    NSMenu *main=''')
s=s.replace('// WORKSPACE_TESTS',Path('tests/Workspace.inc').read_text())
s=s.replace('// KEYBOARD_TESTS',Path('tests/KeyboardPanels.inc').read_text())
s=s.replace('NSPasteboard *board=NSPasteboard.generalPasteboard;', 'RNTestBoard *board=testBoard;')
s=s.replace('if ([dialog.alert runModal]!=NSAlertFirstButtonReturn','''if (testPaste==2) board.changeCount++;
    if (testPaste==3) _video=nil;
    if (testPaste==4) _screen.forwarding=NO;
    if (!testPaste''')
s=s.replace('![self restoreTypingFocus]', 'testPaste==5')
s=s.replace('_screen=[[Screen alloc]', '_screen=[[TestTypingScreen alloc]')
s=s.replace('@interface App : NSObject',Path('tests/PasteStub.inc').read_text()+'\n@interface App : NSObject')
assert 'NSPasteboard.generalPasteboard' not in s and '[dialog.alert runModal]' not in s
s=s.replace('// QUICK_TESTS',Path('tests/QuickMenu.inc').read_text())
s=s.replace('// PROFILE_TESTS',Path('tests/Profiles.inc').read_text())
s=s.replace('imageViewWithImage:NSApp.applicationIconImage', 'imageViewWithImage:[[NSImage alloc] initWithContentsOfFile:[NSProcessInfo.processInfo.environment[@"OUT"] stringByAppendingPathComponent:@"Prizma.iconset/icon_128x128.png"]]')

# Simulate loss, one timeout and successful view-only recovery. Never contact
# the LAN, launch a real stream or forward input from this test executable.
s=s.replace('@interface App : NSObject','''static BOOL rnExercising;
static unsigned rnLaunches,rnCancels;
@interface RecoveryFixture : Control
@end
@implementation RecoveryFixture
- (BOOL)paired { return YES; }
- (BOOL)transientFailure { return rnLaunches==2; }
- (BOOL)occupied { return NO; }
- (NSDictionary *)launchMode:(NSString *)mode mbps:(unsigned)rate {
    assert([mode isEqual:@"auto"]);
    ++rnLaunches;
    assert(rate==(rnLaunches==1 ? 60 : 50));
    return rnLaunches==2 ? nil : @{};
}
- (void)close { ++rnCancels; }
@end
static int fixturePlay(Video *v, NSDictionary *cfg, void (^online)(void), void (^offline)(void)) {
    assert(rnLaunches==1 || rnLaunches==3);
    dispatch_sync(dispatch_get_main_queue(),online);
    dispatch_sync(dispatch_get_main_queue(),offline);
    return rnLaunches==1 ? 28 : 0;
}
@interface App : NSObject''')
s=s.replace('Control *c=[[Control alloc] initWithHost:ip];','Control *c=[RecoveryFixture new];')
s=s.replace('int rc=cfg ? play(v,cfg,','int rc=cfg ? fixturePlay(v,cfg,')
s=s.replace('                } else [self input:nil];','''                } else [self input:nil];
                assert(self->_transportReady);
                testTunnel=YES;
                [self menuNeedsUpdate:self->_quickMenu];
                assert(self->_quickAction.action==@selector(stopFromMenu:) && self->_profiles.active==RNHome);
                if (rnLaunches==1) {
                    assert(self->_screen.forwarding);
                    self->_network.ceiling=50;
                } else {
                    assert(!self->_screen.forwarding && self->_viewOnly.state);
                    [self stopFromMenu:self->_quickAction];
                }''')
s=s.replace('if (lost && !c.occupied && [self queueRecovery]) return;', '''if (lost && !c.occupied && [self queueRecovery]) {
                    assert(rnLaunches<=2 && !rnCancels && !self->_screen.forwarding);
                    assert(self->_retry.tries==rnLaunches && self->_retryDue);
                    [self menuNeedsUpdate:self->_quickMenu];
                    assert([self->_quickAction.title containsString:@"Отменить"] && self->_profiles.active==RNHome);
                    self->_retryDue=1;
                    [self refresh:nil];
                    return;
                }''')
s=s.replace('    if (_quitting) [NSApp replyToApplicationShouldTerminate:YES];', '''    if (rnExercising) {
        NSLog(@"Fixture %@ launch %u cancel %u working %d due %llu",text,rnLaunches,rnCancels,_working,_retryDue);
        assert(rnLaunches==3 && rnCancels==1 && !_working && !_retryDue);
        assert(!_viewOnly.state && !_screen.forwarding && _bitrate.selectedTag==60);
        [self resolveProfile];
        assert(_profiles.active==RNVPN && !_working && !_screen.forwarding);
        puts("Quick connect, single launch, disconnect and deferred switch after recovery OK");
        puts("Recovery after loss and timeout, rate ceiling, view-only and cancel OK");
        exit(0);
    }
    if (_quitting) [NSApp replyToApplicationShouldTerminate:YES];''')
assert 'int rc=cfg ? fixturePlay(v,cfg,' in s and 'Control *c=[RecoveryFixture new];' in s
assert 'Control *c=[[Control alloc] initWithHost:ip]' not in s
s=s.replace('NSScreen.screens','testDisplays()').replace('RNDisplayKey(','testKey(').replace('RNFindDisplay(','testFind(')
s=s.replace('@interface App : NSObject',Path("tests/Displays.inc").read_text()+'\n@interface App : NSObject')
s=s.replace('[controller windowWillExitFullScreen:nil]', '[controller windowWillExitFullScreen:[NSNotification notificationWithName:@"exit" object:window]]')
s=s.replace('[controller windowDidExitFullScreen:nil]', '[controller windowDidExitFullScreen:[NSNotification notificationWithName:@"exit" object:window]]')
(d/'UI.m').write_text(s)
