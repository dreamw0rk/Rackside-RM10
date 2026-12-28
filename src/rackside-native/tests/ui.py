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
s=s.replace('#include "Recovery.inc"',Path('Recovery.inc').read_text())
s=s.replace('RNPathForHost(', 'testPath(').replace('[self externalAvailable]', 'testExternal')
s=s.replace('@interface App : NSObject','''static BOOL testTunnel,testExternal,testUnknown,testIntercept,testFresh;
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
    // DEVICE_TESTS
    // WORKSPACE_TESTS
    // KEYBOARD_TESTS
    // QUICK_TESTS
    // PROFILE_TESTS
    assert(!_optionsExpanded && _videoOptions.hidden && !_compactSummary.hidden);
    [_window makeFirstResponder:nil];
    _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua];
    NSView *root=_window.contentView;
    assert(_fps.selectedTag==60 && _bitrate.selectedTag==60);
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
    [self displayLabel];
    [_profiles update:@{@"SessionDisplay":@"missing-screen"}];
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
        if (mode==-1) [self toggleHomeOptions:nil];
        if (mode==0 && _optionsExpanded) [self toggleHomeOptions:nil];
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
                [self updateMode];
                assert([_hint.stringValue containsString:@"VPN"]);
                [_preset selectItemWithTag:2]; [self optionsChanged:_preset];
                _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
            }
        } else if (mode==0) {
            [self changeProfile:[_profileMenu itemWithTag:RNHome]];
            [self toggleAutomatic:_autoMenu];
            _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua];
        }
        if(mode==1) {
            [self toggleHomeOptions:nil];
            assert(_optionsExpanded && !_videoOptions.hidden && _compactSummary.hidden);
            [_window setContentSize:NSMakeSize(780,536)];
            _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
            [_preset selectItemWithTag:3];
            [self optionsChanged:_preset];
            assert(_fps.selectedTag==30 && _bitrate.selectedTag==10);
            [_fps selectItemWithTag:120];
            [self optionsChanged:_fps];
            assert([_hint.stringValue containsString:@"1080p120"]);
        } else if(mode==2) {
            _screen.videoSize=CGSizeMake(1920,1080);
            _inSession=_transportReady=YES;
            [self input:nil];
            assert(![self validateMenuItem:vpn]);
            [self changeProfile:vpn];
            assert(_profiles.active==RNHome);
            [self updateMode];
            _stats.stringValue=@"120.0 FPS";
        } else if(mode==3) {
            _screen.videoSize=CGSizeMake(2304,1440);
            [self updateMode];
            [_liveFPS selectItemWithTag:60]; [self optionsChanged:_liveFPS];
            assert(_fps.selectedTag==60);
            // STRIP_TESTS
            _stats.stringValue=@"59.9 FPS";
        } else if(mode==4) {
            [self selectQuality:2];
            [self updateMode];
            [self panel:nil];
            assert(!_stripVisible && _strip.hidden);
            assert(!_hud.hidden);
            [_hudRateLimit selectItemWithTag:40]; [self optionsChanged:_hudRateLimit];
            assert(_bitrate.selectedTag==40);
            assert(_motionCheck.enabled && !_screen.measurePointer);
            [_motionCheck performClick:nil];
            assert(_motionItem.state && _screen.measurePointer);
            assert(_fastPointerCheck.enabled && !_screen.fastPointer);
            [_fastPointerCheck performClick:nil];
            assert(_fastPointerItem.state && _screen.fastPointer && [_profiles boolForKey:@"FastPointer"]);
            assert(_screen.measurePointer && !_screen.motionReading.count);
            uint64_t epoch=0, sent=nowUS()-2000000;
            RNPoint points[RNPointerCapacity];
            [_screen pointerTargets:points size:_screen.videoSize epoch:&epoch];
            for (unsigned k=0;k<12;k++,sent+=100000)
                [_screen recordTrip:(RNPointerTrip){sent,sent+30000,sent+41000+k*1000,false} epoch:epoch];
            [self updateMotionMeter];
            assert([_motionText.stringValue containsString:@"46.5"] && [_motionText.stringValue containsString:@"52.0"]);
            assert(_motionText.fittingSize.width<=NSWidth(_motionText.frame));
            assert([_motionText.toolTip containsString:@"по форме курсора 12"]);
            NSString *beforeStats=_stats.stringValue;
            [self panel:nil];
            [self showMotionSummary];
            assert([_stats.stringValue containsString:@"Мышь"] && [_stats.toolTip containsString:@"46.5"]);
            [self panel:nil];
            _stats.stringValue=beforeStats;
            assert(_screen.measurePointer && _screen.motionReading.count==12);
            assert(_motionPath.fittingSize.width<=NSWidth(_motionPath.frame));
            [self toggleFastPointer:_fastPointerItem];
            assert(!_fastPointerCheck.state && !_screen.fastPointer && !_screen.motionReading.count && _screen.measurePointer);
            [_fastPointerCheck performClick:nil];
            [_screen pointerTargets:points size:_screen.videoSize epoch:&epoch];
            sent=nowUS()-1800000;
            for (unsigned k=0;k<12;k++,sent+=100000) {
                [_screen recordTrip:(RNPointerTrip){sent,sent+30000,sent+41000+k*1000,true} epoch:epoch];
                [_screen cursorProbe:(RNArrowLocation){0} kind:RNRemotePointer local:k>2 tracking:YES epoch:epoch arrival:sent];
            }
            [self updateMotionMeter];
            assert([_motionPath.stringValue containsString:@"9/12"] && [_motionText.stringValue containsString:@"≈"]);
            puts("Fast mouse toggles without reconnect, separate samples, correct local coverage and stable timing UI OK");
            puts("Live pointer feedback with HUD open and closed OK");
            [_hudLimit selectItemWithTag:20]; [self optionsChanged:_hudLimit];
            assert(_fps.selectedTag==20 && _liveFPS.selectedTag==20);
            [_hudLimit selectItemWithTag:60]; [self optionsChanged:_hudLimit];
            _hudSource.stringValue=@"RM10 HDMI   ·   2304 × 1440";
            _hudColor.stringValue=@"H.265 · до 60 Мбит/с";
            _hudFPS.stringValue=@"59.9 FPS";
            _hudRate.stringValue=@"54.9 Мбит/с";
            _hudRTT.stringValue=@"3 мс";
            _hudTime.stringValue=@"4.5 мс";
            _pipeline[0].stringValue=@"мс · p50/p95     RM10 13.2/14.8     Сборка пакетов 0.3/0.6";
            _pipeline[1].stringValue=@"Декодер 1.9/2.3     Очередь Metal 0.1/0.2     GPU 0.4/0.6";
            _pipeline[2].stringValue=@"Приём → GPU 2.4/3.2    Приём → показ 4.5/11.3    Разброс RTT 1 мс";
            _pipeline[3].stringValue=@"Вход 59.9 FPS    Пропуски 0    Приём >25 мс  1    Автокачество";
            RNFlowSummary flow={.count=1,.intervals=60,.longest={.when=10,.interval=71257,.input=8487,.received=10780,.decoded=10670,.afterGPU=72257}};
            [self updateGapLine:flow now:10];
            assert([_gapLine.stringValue containsString:@"сейчас"] && [_gapLine.toolTip containsString:@"Собранные кадры"]);
            [self updateGapLine:(RNFlowSummary){.intervals=60} now:61000011];
            assert(!_recentGap.interval && [_gapLine.stringValue containsString:@"без пауз"]);
            [self updateGapLine:flow now:4000010];
            assert([_gapLine.stringValue containsString:@"4 с назад"] && [_gapLine.stringValue containsString:@"8.5 мс"]);
            assert(_gapLine.fittingSize.width<=_gapLine.frame.size.width);
            puts("Presentation gap HUD and expiry OK");
        } else if(mode==5) {
            [self panel:nil];
            assert(_hud.hidden);
            [self finish:@""];
            [_window makeFirstResponder:nil];
            [_preset selectItemWithTag:2];
            [self optionsChanged:_preset];
            assert(_fps.selectedTag==60 && _bitrate.selectedTag==60);
        }
        for (int shot=mode==4 ? 36 : mode;;shot=mode) {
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
            [NSString stringWithFormat:@"ui-%d.png",shot] atomically:YES];
        if (shot==mode) break;
        [self input:_menuInput];
        assert(!_screen.forwarding && _viewOnly.state);
        assert(!_motionItem.state && !_motionCheck.enabled && !_screen.motionReading.count);
        assert(!_fastPointerCheck.enabled && ![self validateMenuItem:_fastPointerItem]);
        puts("Pointer meter opt-in, timing display, reset and view-only controls OK");
        }
    }
    _working=_inSession=_transportReady=_didConnect=YES;
    _input.state=YES;
    [self input:_input];
    assert(_screen.forwarding && _recoveryMenu.state);
    [self powerChange:[NSNotification notificationWithName:NSWorkspaceWillSleepNotification object:nil]];
    assert(_sleeping && !_screen.forwarding && !_transportReady && _wakePending);
    assert([self queueRecovery] && _recovering && _retryDue && _viewOnly.state);
    assert(![_profiles boolForKey:@"ViewOnly"]);
    _retryDue=1;
    [self refresh:nil];
    assert(_retryDue==1 && [_status.stringValue containsString:@"пробуждения"]);
    [self powerChange:[NSNotification notificationWithName:NSWorkspaceDidWakeNotification object:nil]];
    assert(!_sleeping && _wakePending && _retryDue<=nowUS() && [_status.stringValue containsString:@"После сна"]);
    [self disconnect:nil];
    assert(!_working && !_recovering && !_retryDue && !_viewOnly.state && !_screen.forwarding && !_wakePending);
    puts("Simulated Mac sleep, wake countdown and explicit cancellation OK");
    assert(![self queueRecovery]);
    [self powerChange:[NSNotification notificationWithName:NSWorkspaceDidWakeNotification object:nil]];
    assert(!_sleeping);
    // RETURN_TESTS
    _fullscreen.state=NO;
    [_bitrate selectItemWithTag:60];
    [self optionsChanged:_bitrate];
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
    [controller windowWillEnterFullScreen:[NSNotification notificationWithName:@"enter" object:window]];
    assert(controller->_transitioning);
    [controller windowDidFailToEnterFullScreen:(id)window];
    assert(!controller->_transitioning && !controller->_fullReady);
    window.styleMask=NSWindowStyleMaskFullScreen;
    controller->_movingDisplay=YES;
    [controller windowWillExitFullScreen:nil];
    assert(controller->_transitioning);
    [controller windowDidFailToExitFullScreen:(id)window];
    assert(!controller->_transitioning && !controller->_movingDisplay && controller->_fullReady);
    assert(controller->_transportReady && !window.switches);
    puts("Full-screen transition failures restore window controls without forcing a Space switch OK");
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
assert '    [NSApp activate];' not in s and '// PROFILE_TESTS' in s
assert '[_window makeKeyAndOrderFront:nil];' not in s
s=s.replace('#include "agent/Controls.inc"',Path("agent/Controls.inc").read_text())
s=s.replace('[[PZGrantPanel alloc] initWithHost:','[[PZFixtureSheet alloc] initWithHost:')
s=s.replace('_window=[[NSWindow alloc] initWithContentRect:', '_window=[[PZFixtureWindow alloc] initWithContentRect:')
s=s.replace('@interface App : NSObject','#include "tests/DesignHost.inc"\n@interface App : NSObject')
s=s.replace('#include "Settings.inc"', Path('Settings.inc').read_text())
s=s.replace('NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Contents/Helpers/prizma-mcp"', 'NSProcessInfo.processInfo.environment[@"OUT"] stringByAppendingPathComponent:@"Prizma.app/Contents/Helpers/prizma-mcp"')
s=s.replace('pages:@[general,image,input] helper:helper pasteboard:nil','pages:@[general,image,input] helper:helper pasteboard:NSPasteboard.pasteboardWithUniqueName')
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
# SSH and WebKit are tested in the separate loopback-only fixture.
s=s.replace('    [_management start];','    assert(_management);')
# Hidden window fixture only. Require the live video and transport checks.
s=s.replace('_screen.typing || NSApp.modalWindow || !_window.keyWindow) return;', '_screen.typing || NSApp.modalWindow) return;')
s=s.replace('    PZImportAdmin(_profiles,[NSUserDefaults rnTestDefaults],PZSupport());','')
assert '[_management start]' not in s and 'PZImportAdmin(_profiles,' not in s
s=s.replace('// DEVICE_TESTS',Path('tests/DeviceProfiles.inc').read_text())
s=s.replace('// STRIP_TESTS',Path('tests/SessionStrip.inc').read_text())
s=s.replace('NSApp.modalWindow || NSEvent.pressedMouseButtons', 'NSApp.modalWindow')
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
s=s.replace('// RETURN_TESTS',Path('tests/ReturnPath.inc').read_text())
s=s.replace('[_video hasRecentPresentation]', '(testFresh || [_video hasRecentPresentation])')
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
- (NSDictionary *)launchMode:(NSString *)mode mbps:(unsigned)rate fps:(unsigned)fps {
    assert(fps==60 || fps==120);
    return [self launchMode:mode mbps:rate];
}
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
s=s.replace('Control *c=PZControl(ip,[NSUserDefaults rnTestDefaults]);','Control *c=[RecoveryFixture new];')
s=s.replace('int rc=cfg ? play(v,cfg,','int rc=cfg ? fixturePlay(v,cfg,')
s=s.replace('                } else [self input:nil];','''                } else [self input:nil];
                assert(self->_transportReady);
                testTunnel=YES;
                [self menuNeedsUpdate:self->_quickMenu];
                assert(self->_quickAction.action==@selector(stopFromMenu:) && self->_profiles.active==RNHome);
                if (rnLaunches==1) {
                    assert(self->_screen.forwarding && self->_video.hasLoupe);
                    assert(self->_agentItem && !self->_agent && self->_agentBadge.hidden);
                    assert([self validateMenuItem:self->_agentItem]);
                    [self agentAccess:self->_agentItem];
                    assert(self->_agent.state==PZAgentWaiting && !self->_agentBadge.hidden);
                    assert([self->_agentBadge.title containsString:@"MCP"] && !NSIsEmptyRect(self->_screen.cursorExclusion));
                    assert([self interceptForAgent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
                        modifierFlags:0 timestamp:0 windowNumber:0 context:nil characters:@""
                        charactersIgnoringModifiers:@"" isARepeat:NO keyCode:53]]);
                    assert(!self->_agent && self->_agentBadge.hidden);
                    [self agentAccess:self->_agentItem];
                    [self displayStateChanged:[NSNotification notificationWithName:NSWorkspaceScreensDidSleepNotification object:nil]];
                    assert(!self->_agent && !self->_screen.agentHasPointer && self->_screenAsleep);
                    [self agentAccess:self->_agentItem];
                    assert(!self->_agent);
                    [self displayStateChanged:[NSNotification notificationWithName:NSWorkspaceSessionDidResignActiveNotification object:nil]];
                    [self displayStateChanged:[NSNotification notificationWithName:NSWorkspaceScreensDidWakeNotification object:nil]];
                    assert(!self->_screenAsleep && self->_sessionInactive);
                    [self displayStateChanged:[NSNotification notificationWithName:NSWorkspaceSessionDidBecomeActiveNotification object:nil]];
                    assert(!self->_sessionInactive && !self->_agent);
                    puts("Display sleep and inactive session stop MCP and reset visibility OK");
                    puts("MCP opt-in, visible indicator, local Esc and cleanup OK");
                    [self toggleLens:nil];
                    assert(self->_lensOn && self->_lensMenu.state);
                    [self toggleLens:nil];
                    assert(!self->_lensOn && !self->_lensMenu.state);
                    [self copyVideoText:nil];
                    assert(self->_capture && !self->_screen.forwarding && self->_bar.hidden);
                    assert(![self validateMenuItem:self->_deviceMenu] && ![self validateMenuItem:self->_menuInput]);
                    [self->_capture cancelOperation:nil];
                    assert(!self->_capture && self->_inSession && self->_screen.forwarding);
                    [self device:self->_deviceMenu];
                    assert(self->_management && !self->_screen.forwarding && self->_inSession);
                    [self input:nil];
                    assert(!self->_screen.forwarding && ![self validateMenuItem:self->_menuInput]);
                    [self device:self->_deviceMenu];
                    assert(!self->_management && self->_screen.forwarding && self->_inSession);
                    [self device:self->_deviceMenu];
                    assert(!self->_screen.forwarding);
                    self->_network.ceiling=50;
                    [self powerChange:[NSNotification notificationWithName:NSWorkspaceWillSleepNotification object:nil]];
                    assert(self->_wakePending && !self->_screen.forwarding && self->_sleeping);
                } else {
                    assert(!self->_screen.forwarding && self->_viewOnly.state);
                    assert(self->_management && !self->_resumeInput && !self->_wakePending);
                    assert([self->_window.title containsString:@"После сна"]);
                    puts("Wake, timeout, automatic retry and restored session with HID disabled OK");
                    [self device:self->_deviceMenu];
                    assert(!self->_screen.forwarding && self->_inSession);
                    assert(self->_recoveredViewOnly && self->_awaitingVideo && self->_languageUnknown);
                    [self input:self->_menuInput];
                    assert(!self->_screen.forwarding && self->_viewOnly.state && self->_awaitingVideo);
                    testFresh=YES;
                    [self showRestoredVideo];
                    assert(!self->_screen.forwarding && !self->_awaitingVideo && self->_recoveredViewOnly);
                    testFresh=NO;
                    [self input:self->_menuInput];
                    assert(!self->_screen.forwarding && self->_viewOnly.state);
                    testFresh=YES;
                    [self input:self->_menuInput];
                    assert(self->_screen.forwarding && !self->_recoveredViewOnly);
                    self->_input.state=NSControlStateValueOff;
                    [self input:nil];
                    testFresh=NO;
                    puts("No remote input until fresh presentation and explicit local shortcut OK");
                    [self copyVideoText:nil];
                    assert(self->_capture && !self->_screen.forwarding);
                    [self endCapture:NO];
                    assert(!self->_capture && !self->_screen.forwarding);
                    puts("Video text selection: release and restore input, management exclusion and view-only recovery OK");
                    puts("Device view: stream retained, HID suspended, explicit return, no HID after recovery OK");
                    [self stopFromMenu:self->_quickAction];
                }''')
s=s.replace('if (lost && !c.occupied && [self queueRecovery]) return;', '''if (lost && !c.occupied && [self queueRecovery]) {
                    assert(rnLaunches<=2 && !rnCancels && !self->_screen.forwarding);
                    assert(self->_retry.tries==rnLaunches && self->_retryDue);
                    [self menuNeedsUpdate:self->_quickMenu];
                    assert([self->_quickAction.title containsString:@"Отменить"] && self->_profiles.active==RNHome);
                    if (self->_sleeping) {
                        [self refresh:nil];
                        assert(self->_wakePending && self->_retryDue && rnLaunches==1);
                        [self powerChange:[NSNotification notificationWithName:NSWorkspaceDidWakeNotification object:nil]];
                    }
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
assert 'Control *c=PZControl(ip,' not in s
s=s.replace('NSScreen.screens','testDisplays()').replace('RNDisplayKey(','testKey(').replace('RNFindDisplay(','testFind(')
s=s.replace('@interface App : NSObject',Path("tests/Displays.inc").read_text()+'\n@interface App : NSObject')
s=s.replace('[controller windowWillExitFullScreen:nil]', '[controller windowWillExitFullScreen:[NSNotification notificationWithName:@"exit" object:window]]')
s=s.replace('[controller windowDidExitFullScreen:nil]', '[controller windowDidExitFullScreen:[NSNotification notificationWithName:@"exit" object:window]]')
(d/'UI.m').write_text(s)
