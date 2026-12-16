"""Snapshot the actual form in an isolated defaults suite, with simulated data and no visible window."""
from pathlib import Path
import sys
d=Path(sys.argv[1])
s=Path("App.m").read_text().replace('[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular]', '[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory]').replace('[_window makeKeyAndOrderFront:nil];','[_window displayIfNeeded];')
s=s.replace('    [NSApp activate];','''    _host.stringValue=@"192.168.1.36";
    [_window makeFirstResponder:nil];
    _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameAqua];
    NSView *root=_window.contentView;
    assert([self.resolution isEqual:@"auto"] && _fps.selectedTag==60 && _bitrate.selectedTag==60);
    for(int mode=0;mode<6;mode++) {
        if(mode==1) {
            [_window setContentSize:NSMakeSize(780,536)];
            _window.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
            [_resolution selectItemAtIndex:4];
            [_preset selectItemWithTag:3];
            [self optionsChanged:_preset];
            assert(_detail.enabled && _fps.selectedTag==30 && _bitrate.selectedTag==10);
            assert([_detail.menu itemWithTag:444].enabled && ![_detail.menu itemWithTag:422].enabled);
            [_detail selectItemWithTag:444];
            [self optionsChanged:_detail];
            assert(_detail.selectedTag==444 && !_resolution.enabled && _resolution.indexOfSelectedItem==5);
        } else if(mode==2) {
            _screen.videoSize=CGSizeMake(1920,1080);
            _rgbSession=_inSession=_transportReady=YES;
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
    exit(0);''')
s=s.replace('- (BOOL)confirmSwitch:(RNChroma)target {', '- (BOOL)confirmSwitch:(RNChroma)target { return YES; }\n- (BOOL)unusedSwitch:(RNChroma)target {')
assert '    [NSApp activate];' not in s and '_host.stringValue=@"192.168.1.36";' in s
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
    NSMenu *main=''')
s=s.replace('imageViewWithImage:NSApp.applicationIconImage', 'imageViewWithImage:[[NSImage alloc] initWithContentsOfFile:[NSProcessInfo.processInfo.environment[@"OUT"] stringByAppendingPathComponent:@"Prizma.iconset/icon_128x128.png"]]')
(d/'UI.m').write_text(s)
