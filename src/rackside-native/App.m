// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"
#import "DisplayColor.h"
#import "Surface.h"
#import "Displays.h"
#import "Profiles.h"
#import "DevicePane.h"
#import "TextCapture.h"
#import "SessionStrip.h"
#import <Carbon/Carbon.h>
#import "DeviceProfiles.h"
#import "ConnectionSidebar.h"
#import "ProfileRoute.h"
#import "KeyboardPanels.h"
#import "Workspace.h"
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
static NSString *const RNSessionTip=@"⌘P  Команды    ·    ⌘I  Панель    ·    ⇧⌘I  Графики    ·    ⌘D  Отключиться";

// Same masked, non-activating window as the RM10 Enhanced harness. Full
// resolution rendering, no HID path. Nothing from HDMI is written to disk.
static int measure(BOOL pipeMode) {
    struct stat st;
    if (fstat(STDIN_FILENO,&st) || !S_ISFIFO(st.st_mode)) return 19;
    NSData *in=pipeMode ? [@"{\"pipe\":true}" dataUsingEncoding:NSUTF8StringEncoding] : [NSFileHandle.fileHandleWithStandardInput readDataToEndOfFile];
    if (!in.length || in.length>1048576) return 20;
    NSDictionary *config=[NSJSONSerialization JSONObjectWithData:in options:0 error:NULL];
    if (![config isKindOfClass:NSDictionary.class]) return 20;
    measuring=true;
    // Optional local metering panel. Its drawable only receives a solid
    // clear. The same video pass is retained on a private GPU texture.
    indicator=getenv("RM10_INDICATOR") && !strcmp(getenv("RM10_INDICATOR"),"1");
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [NSApp finishLaunching];
    CGFloat scale=NSScreen.mainScreen.backingScaleFactor ?: 2;
    NSRect rect=NSMakeRect(0,0,2304/scale,1440/scale);
    if (indicator) rect=NSMakeRect(0,0,72,45);
    NSPanel *panel=[[NSPanel alloc] initWithContentRect:indicator?rect:NSMakeRect(0,0,3,3)
        styleMask:NSWindowStyleMaskNonactivatingPanel|NSWindowStyleMaskBorderless
        backing:NSBackingStoreBuffered defer:NO];
    panel.ignoresMouseEvents=YES;
    panel.hidesOnDeactivate=NO;
    panel.restorable=NO;
    panel.hasShadow=NO;
    panel.releasedWhenClosed=NO;
    panel.backgroundColor=NSColor.clearColor;
    panel.opaque=NO;
    NSView *view=[[NSView alloc] initWithFrame:rect];
    CAMetalLayer *layer=[CAMetalLayer layer];
    view.layer=layer;
    view.wantsLayer=YES;
    [panel.contentView addSubview:view];
    NSView *mask=[[NSView alloc] initWithFrame:rect];
    mask.wantsLayer=YES;
    mask.layer.backgroundColor=[NSColor colorWithWhite:0.1 alpha:1].CGColor;
    if (!indicator) [panel.contentView addSubview:mask];
    [panel setFrameOrigin:NSScreen.mainScreen.frame.origin];
    panel.level=NSFloatingWindowLevel;
    [panel orderFrontRegardless];
    // Preserve the historical benchmark by default. An explicit local
    // experiment can reproduce the policy of a normal Mac session.
    RNDisplayPolicy policy=[config[@"pacing"] integerValue];
    if (policy<RNBaseline || policy>RNPredict) policy=RNAdaptive;
    Video *video=[[Video alloc] initWithLayer:layer policy:policy];
    if (!video) return 25;
    if (!pipeMode && [config[@"drawables"] integerValue]==3 && (policy==RNImmediate || policy==RNAdaptive))
        layer.maximumDrawableCount=3;
    NSInteger limit=pipeMode ? [NSProcessInfo.processInfo.environment[@"RM10_TEST_FPS"] integerValue] :
        [config[@"displayFPS"] integerValue];
    [video setDisplayFPS:RNDisplayFPS(limit)];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            int rc=play(video,config,nil,nil);
            usleep(160000);
            dispatch_async(dispatch_get_main_queue(),^{ [panel orderOut:nil]; exit(rc); });
        }
    });
    [NSApp run];
    return 23;
}

@interface App : NSObject <NSApplicationDelegate,NSWindowDelegate,NSTextFieldDelegate,NSMenuDelegate,NSMenuItemValidation>
@end
@implementation App {
    RNProfiles *_profiles;
    RNConnectionSidebar *_sidebar;
    PZDevicePane *_management;
    PZTextCapture *_capture;
    NSMenu *_languageMenu;
    NSMenuItem *_followMac,*_quickPaste;
    NSButton *_languageButton,*_pasteButton,*_copyButton,*_manageSession;
    BOOL _captureInput,_languageUnknown;
    NSString *_macLanguage;
    NSButton *_manage;
    NSMenuItem *_deviceMenu,*_quickDevice;
    NSString *_pendingPIN;
    BOOL _resumeInput;
    NSTextField *_heading;
    NSButton *_favorite,*_editConnection,*_saveConnection;
    NSButton *_automatic;
    NSMenuItem *_autoMenu,*_iconMenu,*_quickAuto,*_quickInfo,*_quickAction;
    NSStatusItem *_statusItem;
    NSMenu *_quickMenu;
    NSTextField *_subtitle;
    NSString *_autoReason;
    dispatch_source_t _routeWatch;
    BOOL _autoPending,_quickTracking;
    uint64_t _autoDue;
    NSSegmentedControl *_profilePicker;
    NSMenu *_profileMenu;
    NSWindow *_window;
    Screen *_screen;
    NSView *_home, *_bar, *_container;
    NSColor *_savedBackground;
    BOOL _fullReady,_changingRoot;
    NSTextField *_host,*_status,*_stats;
    NSButton *_verify,*_start,*_input,*_viewOnly,*_fullscreen;
    NSPopUpButton *_preset,*_fps,*_bitrate,*_liveFPS;
    NSTextField *_hint;
    NSMenu *_fpsMenu,*_inputMenu,*_scrollMenu,*_displayMenu;
    NSMenuItem *_macMenu,*_pasteMenu,*_bindingsItem;
    NSMenu *_bindings;
    NSButton *_displayButton;
    BOOL _movingDisplay,_transitioning;
    Video *_video;
    BOOL _enteredForSession, _transportReady, _showHUD;
    NSVisualEffectView *_hud;
    PZSessionStrip *_strip;
    NSMenu *_favoriteMenu,*_presetMenu;
    NSMenuItem *_stripMenu,*_lensMenu;
    BOOL _rejoinRequested;
    BOOL _stripVisible,_stripPinned,_nearEdge,_lensOn,_wakePending;
    uint64_t _hoverDue,_hideDue,_noteUntil;
    id _mouseMonitor;
    NSTimer *_stripTimer;
    NSTextField *_hudSource, *_hudFPS, *_hudRate, *_hudRTT, *_hudTime, *_hudColor;
    NSPopUpButton *_hudLimit;
    NSButton *_hudInput;
    NSPopUpButton *_hudRateLimit;
    unsigned _requestMbps;
    unsigned _rttFloor;
    NSMenuItem *_menuInput, *_menuHUD;
    NSMenu *_pacingMenu;
    RNDisplayPolicy _mode;
    BOOL _inSession,_working,_quitting;
    NSMenuItem *_recoveryMenu,*_qualityMenu,*_cursorMenu;
    NSTextField *_pipeline[4];
    RNReconnectState _retry;
    RNNetwork _network;
    Control *_control;
    RNHistory *_history;
    NSPanel *_graphs;
    RNPalette *_palette;
    NSMenu *_sessionMenu,*_imageMenu;
    RNSourceColor _sourceColor;
    NSMenuItem *_iccStatus;
    NSMenuItem *_betterChroma,*_imageStatus,*_detail422,*_detailStatus;
    BOOL _asked422;
    unsigned _sharpness,_scaleMode;
    BOOL _fitsPixels,_retina;
    BOOL _cancelled,_recovering,_sleeping,_didConnect,_wakeDisconnect;
    uint64_t _retryDue;
    NSTimeInterval _last;
}
static NSTextField *label(NSString *text,CGFloat size,CGFloat weight,NSColor *color) {
    NSTextField *l=[NSTextField labelWithString:text];
    l.font=[NSFont systemFontOfSize:size weight:weight];
    l.textColor=color;
    l.alignment=NSTextAlignmentCenter;
    l.maximumNumberOfLines=2;
    l.lineBreakMode=NSLineBreakByWordWrapping;
    return l;
}
static NSTextField *fieldLabel(NSView *parent, NSString *text,NSRect rect,CGFloat size,BOOL bold) {
    NSTextField *field=label(text,size,bold?NSFontWeightSemibold:NSFontWeightRegular,
                            bold?NSColor.labelColor:NSColor.secondaryLabelColor);
    field.alignment=NSTextAlignmentLeft;
    field.frame=rect;
    [parent addSubview:field];
    return field;
}
- (NSPopUpButton *)popup:(NSView *)parent label:(NSString *)name y:(int)y symbol:(NSString *)symbol titles:(NSArray *)titles tags:(NSArray *)tags {
    NSImageView *glyph=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:symbol accessibilityDescription:nil]];
    glyph.contentTintColor=NSColor.controlAccentColor;
    glyph.symbolConfiguration=[NSImageSymbolConfiguration configurationWithPointSize:16 weight:NSFontWeightMedium];
    glyph.frame=NSMakeRect(18,y+4,24,24);
    [parent addSubview:glyph];
    fieldLabel(parent,name,NSMakeRect(52,y+4,224,22),14,YES);
    NSPopUpButton *popup=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(292,y,280,32) pullsDown:NO];
    popup.accessibilityLabel=name;
    [popup addItemsWithTitles:titles];
    for (NSInteger i=0;i<popup.numberOfItems;i++) [popup itemAtIndex:i].tag=[tags[i] integerValue];
    popup.target=self;
    popup.action=@selector(optionsChanged:);
    [parent addSubview:popup];
    return popup;
}
static NSButton *symbolButton(NSView *parent,id owner,SEL action,NSString *symbol,NSString *title,NSRect frame) {
    NSImage *image=[NSImage imageWithSystemSymbolName:symbol accessibilityDescription:title];
    NSButton *button=[NSButton buttonWithImage:image target:owner action:action];
    button.bordered=NO;
    button.frame=frame;
    button.toolTip=title;
    button.accessibilityLabel=title;
    [parent addSubview:button];
    return button;
}
- (NSTextField *)metric:(NSString *)name x:(CGFloat)x help:(NSString *)help {
    NSTextField *tag=fieldLabel(_hud,name,NSMakeRect(x,83,138,18),12,NO);
    NSTextField *value=fieldLabel(_hud,@"—",NSMakeRect(x,54,145,29),18,YES);
    value.font=[NSFont monospacedDigitSystemFontOfSize:18 weight:NSFontWeightSemibold];
    value.maximumNumberOfLines=1;
    value.accessibilityLabel=name;
    value.toolTip=tag.toolTip=help;
    return value;
}
- (unsigned)presetRate:(NSInteger)tag {
    if (tag==1) return 150;
    if (tag==2) return 60;
    if (tag==4) return 25;
    if (tag==5) return 100;
    return 10;
}
- (void)refreshRates {
    unsigned savedFPS=RNDisplayFPS([_profiles integerForKey:@"DisplayFPS"]);
    [_fps selectItemWithTag:savedFPS];
    unsigned saved=RNMbps([_profiles integerForKey:@"VideoMbps"]);
    [_bitrate selectItemWithTag:saved];
    _preset.toolTip=@"Запрос HEVC до 150 Мбит/с. Фактическая скорость зависит от прошивки, изображения и сети.";
    _strip.quality.toolTip=_preset.toolTip;
    for (NSMenu *menu in @[_preset.menu,_strip.quality.menu,_presetMenu]) {
        for (NSMenuItem *item in menu.itemArray) {
            if (!item.tag) continue;
            NSString *name=PZPresetNames()[[PZPresetTags() indexOfObject:@(item.tag)]];
            item.title=[NSString stringWithFormat:@"%@ · %u Мбит/с",name,[self presetRate:item.tag]];
            item.toolTip=[NSString stringWithFormat:@"%d FPS · %u Мбит/с",item.tag==3 ? 30 : 60,[self presetRate:item.tag]];
        }
    }
}
- (BOOL)pendingStreamOptions {
    if (!_transportReady || _screen.typing) return NO;
    unsigned requested=RNMbps(_bitrate.selectedTag);
    return (_requestMbps && requested!=_requestMbps) || (_detail422.state==NSControlStateValueOn)!=_asked422;
}
- (void)selectQuality:(NSInteger)tag {
    if (tag<1 || tag>5 || _management || _capture || (_working && !_transportReady)) return;
    [_preset selectItemWithTag:tag];
    [self optionsChanged:_preset];
}
- (void)menuQuality:(NSMenuItem *)sender { [self selectQuality:sender.tag]; }
- (void)qualityStatus {
    if (!_stripVisible) return;
    unsigned requested=RNMbps(_bitrate.selectedTag),fps=RNDisplayFPS(_fps.selectedTag);
    NSString *rate=_requestMbps && requested!=_requestMbps ?
        [NSString stringWithFormat:@"%u → %u Мбит/с при новом сеансе",_requestMbps,requested] :
        [NSString stringWithFormat:@"Запрос до %u Мбит/с",requested];
    if ((_detail422.state==NSControlStateValueOn)!=_asked422)
        rate=_asked422 ? @"Остановить передачу 4:2:2 при новом сеансе" : @"Запросить 4:2:2 при новом сеансе";
    _strip.note=[NSString stringWithFormat:@"%u FPS на Mac   ·   %@   ·   %@",fps,rate,
        _screen.forwarding ? @"Управление" : @"Только просмотр"];
}
- (void)recoveryStatus {
    if (!_recovering) return;
    uint64_t now=nowUS();
    unsigned remaining=_retryDue>now ? (unsigned)((_retryDue-now+999999)/1000000) : 0;
    NSString *reason=_wakePending ? @"После сна" : @"Связь прервалась";
    NSString *when=remaining ? [NSString stringWithFormat:@"через %u с",remaining] : @"подключаемся…";
    NSString *summary=_sleeping ? @"Ожидаем пробуждения Mac" :
        [NSString stringWithFormat:@"%@ · попытка %u из %u %@",reason,_retry.tries,RNMaxRetries,when];
    if (!_retry.tries && !_sleeping) summary=@"Применяем настройки сеанса…";
    _window.title=[@"Prizma   ·   " stringByAppendingString:summary];
    _status.stringValue=[summary stringByAppendingString:@"   ·   ⌘D отменить"];
    _history.status=summary;
}
- (NSArray *)favoriteKeys {
    return _profiles.settings[@"SessionFavorites"] ?: PZFavoriteDefaults();
}
- (void)reloadFavorites {
    NSArray *selected=self.favoriteKeys;
    [_favoriteMenu removeAllItems];
    [_favoriteMenu addItem:[NSMenuItem sectionHeaderWithTitle:@"До трёх кнопок на панели"]];
    for (NSInteger tag=1;tag<=106;tag++) {
        if (tag>8 && tag<101) continue;
        NSString *title=PZFavoriteTitle(tag,_screen.shortcutRows);
        BOOL chosen=[selected containsObject:@(tag)];
        if (!title && !chosen) continue;
        if (tag==101) [_favoriteMenu addItem:NSMenuItem.separatorItem];
        if (tag>=101) title=[NSString stringWithFormat:@"Набор %ld  ·  %@",(long)tag-100,title ?: @"Отключено"];
        NSMenuItem *item=[_favoriteMenu addItemWithTitle:title action:@selector(favoriteKey:) keyEquivalent:@""];
        item.target=self;
        item.tag=tag;
        item.state=chosen;
    }
    [_favoriteMenu addItem:NSMenuItem.separatorItem];
    [_favoriteMenu addItemWithTitle:@"Вернуть стандартные" action:@selector(favoriteKey:) keyEquivalent:@""].target=self;
    [_strip configureKeys:selected rows:_screen.shortcutRows];
    [self syncStrip];
}
- (void)favoriteKey:(NSMenuItem *)sender {
    if (sender.menu!=_favoriteMenu || _screen.typing || _management || _capture) return;
    NSMutableArray *keys=[self.favoriteKeys mutableCopy];
    NSNumber *tag=@(sender.tag);
    if (!sender.tag) keys=[PZFavoriteDefaults() mutableCopy];
    else if ([keys containsObject:tag]) [keys removeObject:tag];
    else if (keys.count<3 && PZFavoriteTitle(sender.tag,_screen.shortcutRows)) [keys addObject:tag];
    else { NSBeep(); return; }
    [_profiles update:@{@"SessionFavorites":keys}];
    [self reloadFavorites];
}
- (void)syncStrip {
    if (!_strip) return;
    [_strip.quality selectItemWithTag:_preset.selectedTag];
    [_strip showRejoin:self.pendingStreamOptions];
    [_strip updateInput:_screen.forwarding typing:_screen.typing language:_languageButton.title
        lens:_lensOn available:_stripVisible && _transportReady && _video.hasLoupe pinned:_stripPinned];
    _lensMenu.state=_lensOn;
    _stripMenu.state=_stripVisible;
    if (_stripVisible && nowUS()>=_noteUntil) [self qualityStatus];
}
- (void)resetTools {
    [_stripTimer invalidate];
    _stripVisible=_stripPinned=_nearEdge=_lensOn=NO;
    _hoverDue=_hideDue=0;
    _strip.hidden=YES;
    _stripMenu.state=_lensMenu.state=NSControlStateValueOff;
    if (_video && _transportReady) [_video setLoupePoint:CGPointZero displayedSize:CGSizeZero];
}
- (void)showStrip:(BOOL)visible pinned:(BOOL)pinned {
    if (visible && (!_transportReady || _capture || _management || _transitioning || _sleeping || NSApp.modalWindow)) return;
    [_stripTimer invalidate];
    _hoverDue=_hideDue=0;
    _stripPinned=visible && pinned;
    if (_stripVisible!=visible) {
        if (visible) {
            [_screen releaseAll];
            _showHUD=NO;
            _menuHUD.state=NSControlStateValueOff;
        }
        _stripVisible=visible;
        [self layout];
        if (_transportReady && !_capture && !_management) [_window makeFirstResponder:_screen];
    }
    _noteUntil=0;
    [self syncStrip];
    [self qualityStatus];
}
- (void)toggleStrip:(id)sender { [self showStrip:!_stripVisible pinned:YES]; }
- (void)toggleLens:(id)sender {
    if (!_transportReady || _management || _capture || !_video.hasLoupe) return;
    _lensOn=!_lensOn;
    [self updateLens:_window.mouseLocationOutsideOfEventStream];
    [self syncStrip];
    if (_lensOn) [_screen showBriefStatus:@"Лупа 2×   ·   ⌘G для выключения"];
}
- (void)updateLens:(NSPoint)location {
    if (!_lensOn || !_window.keyWindow || !_transportReady || _capture || _management || _sleeping) {
        [_video setLoupePoint:CGPointZero displayedSize:CGSizeZero];
        return;
    }
    NSPoint point=[_screen convertPoint:location fromView:nil];
    NSRect fit=RNFitRect(_screen.bounds,_screen.videoSize);
    if (!NSPointInRect(point,fit) || NSPointInRect(point,_screen.cursorExclusion)) {
        [_video setLoupePoint:CGPointZero displayedSize:CGSizeZero];
        return;
    }
    CGPoint uv=CGPointMake((point.x-NSMinX(fit))/NSWidth(fit),1-(point.y-NSMinY(fit))/NSHeight(fit));
    [_video setLoupePoint:uv displayedSize:fit.size];
}
- (void)trackStripPoint:(NSPoint)p time:(uint64_t)time fullscreen:(BOOL)full {
    BOOL top=full && PZAtRevealEdge(p,_window.contentView.bounds);
    if (top && !_nearEdge && !_stripVisible && !_showHUD && !_screen.typing) _hoverDue=time+260000;
    if (!top) _hoverDue=0;
    _nearEdge=top;
    if (!_stripVisible || _stripPinned) return;
    if (top || NSPointInRect(p,NSInsetRect(_strip.frame,-10,-14))) _hideDue=0;
    else if (!_hideDue) _hideDue=time+1450000;
}
- (void)stripTick:(uint64_t)time {
    if (!_hoverDue && !_hideDue) return;
    if (!_transportReady || _management || _capture || _transitioning || _sleeping ||
        _screen.typing || _showHUD || NSApp.modalWindow || NSEvent.pressedMouseButtons) {
        _hoverDue=_hideDue=0;
        return;
    }
    if (_hoverDue && time>=_hoverDue && _nearEdge) [self showStrip:YES pinned:NO];
    else if (_hideDue && time>=_hideDue && !_stripPinned) [self showStrip:NO pinned:NO];
}
- (void)trackPointer:(NSEvent *)event {
    if (event.window!=_window || !_window.keyWindow || !_transportReady || _capture || _management) return;
    if (_lensOn) [self updateLens:event.locationInWindow];
    if (_fullReady || _stripVisible) {
        NSPoint p=[_window.contentView convertPoint:event.locationInWindow fromView:nil];
        uint64_t before=_hoverDue ?: _hideDue;
        [self trackStripPoint:p time:nowUS() fullscreen:_fullReady];
        if (before!=(_hoverDue ?: _hideDue)) {
            [_stripTimer invalidate];
            [self scheduleStripTimer];
        }
    }
}
- (void)stripAction:(PZStripAction)action sender:(NSControl *)sender {
    if (!_transportReady || !_stripVisible || _capture || _management || _transitioning || _sleeping || NSApp.modalWindow) return;
    [_window makeFirstResponder:_screen];
    switch (action) {
        case PZInput: [self input:_menuInput]; break;
        case PZRejoin:
            if (!self.pendingStreamOptions) return;
            [self showStrip:NO pinned:NO];
            [self disconnect:nil];
            _rejoinRequested=YES;
            return;
        case PZQuality: _noteUntil=0; [self selectQuality:_strip.quality.selectedTag]; break;
        case PZLanguage: [self changeLanguage:sender]; break;
        case PZMagnify: [self toggleLens:sender]; break;
        case PZCopy: [self copyVideoText:sender]; break;
        case PZPaste: [self pasteFromMac:_pasteMenu]; break;
        case PZStats: [self panel:nil]; break;
        case PZDevice: [self device:nil]; break;
        case PZPin:
            _stripPinned=!_stripPinned;
            [_stripTimer invalidate];
            _hideDue=_stripPinned ? 0 : nowUS()+1450000;
            [self scheduleStripTimer];
            break;
        case PZClose: [self showStrip:NO pinned:NO]; break;
        case PZFavorites:
            [_screen releaseAll];
            [_favoriteMenu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,0) inView:sender];
            break;
        case PZSendFavorite: {
            NSInteger tag=sender.tag;
            if (![_strip.keys containsObject:(NSButton *)sender] || ![self.favoriteKeys containsObject:@(tag)] ||
                !_screen.forwarding || _screen.typing || ![_screen active] ||
                !PZFavoriteTitle(tag,_screen.shortcutRows)) return;
            [_screen releaseAll];
            BOOL ok=tag>=101 ? [_screen sendChord:RNRowChord(_screen.shortcutRows[tag-101])] :
                               [_screen remoteCommand:tag];
            if (!ok) NSBeep();
            break;
        }
    }
    [self syncStrip];
}
- (void)installStrip {
    _strip=[[PZSessionStrip alloc] initWithFrame:NSMakeRect(0,0,704,124)];
    [_container addSubview:_strip];
    __weak App *owner=self;
    _strip.action=^(PZStripAction action,NSControl *sender){ [owner stripAction:action sender:sender]; };
    _mouseMonitor=[NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskMouseMoved|NSEventMaskLeftMouseDragged|
        NSEventMaskRightMouseDragged|NSEventMaskOtherMouseDragged handler:^NSEvent *(NSEvent *event){
        [owner trackPointer:event];
        return event;
    }];
}
- (void)scheduleStripTimer {
    uint64_t due=_hoverDue ?: _hideDue;
    if (!due || _stripTimer.valid) return;
    uint64_t now=nowUS();
    __weak App *owner=self;
    _stripTimer=[NSTimer scheduledTimerWithTimeInterval:due>now ? (due-now)/1e6 : .001 repeats:NO block:^(NSTimer *timer){
        App *app=owner;
        if (!app) return;
        app->_stripTimer=nil;
        [app stripTick:nowUS()];
        [app scheduleStripTimer];
    }];
}
- (void)buildPanel {
    _hud=[[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0,0,620,298)];
    _hud.material=NSVisualEffectMaterialHUDWindow;
    _hud.blendingMode=NSVisualEffectBlendingModeWithinWindow;
    _hud.state=NSVisualEffectStateActive;
    _hud.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    _hud.wantsLayer=YES;
    _hud.layer.cornerRadius=18;
    _hud.layer.cornerCurve=kCACornerCurveContinuous;
    _hud.layer.masksToBounds=YES;
    _hud.layer.borderWidth=1;
    _hud.layer.borderColor=[NSColor colorWithWhite:1 alpha:0.16].CGColor;
    _hud.hidden=YES;
    [_container addSubview:_hud];
    NSImageView *mark=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:@"display" accessibilityDescription:nil]];
    mark.contentTintColor=NSColor.systemTealColor;
    mark.frame=NSMakeRect(21,113,23,22);
    [_hud addSubview:mark];
    _hudSource=fieldLabel(_hud,@"RM10 HDMI",NSMakeRect(52,112,323,22),15,YES);
    _hudColor=fieldLabel(_hud,@"",NSMakeRect(359,111,210,22),13,NO);
    _hudColor.alignment=NSTextAlignmentRight;
    _hudColor.toolTip=@"Текущий профиль потока Prizma OS";
    symbolButton(_hud,self,@selector(panel:),@"xmark.circle.fill",@"Скрыть панель  ⌘I",NSMakeRect(577,110,29,27));
    _hudFPS=[self metric:@"Показ на Mac" x:22 help:@"Показанные кадры в секунду. Если меток показа нет, выводится частота завершения GPU."];
    _hudRate=[self metric:@"Поток H.265" x:166 help:@"Полученные видеоданные за последнюю секунду без сетевых заголовков"];
    _hudRTT=[self metric:@"Сеть · RTT" x:332 help:@"Оценка времени туда и обратно по каналу управления Moonlight"];
    _hudTime=[self metric:@"До показа" x:470 help:@"Среднее от поступления собранного кадра на Mac до показа Metal. Без захвата HDMI и сети."];
    _hudLimit=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(17,10,120,32) pullsDown:NO];
    _hudLimit.accessibilityLabel=_liveFPS.accessibilityLabel;
    for (NSMenuItem *item in _fps.itemArray) {
        [_hudLimit addItemWithTitle:item.title];
        _hudLimit.lastItem.tag=item.tag;
    }
    _hudLimit.target=self; _hudLimit.action=@selector(optionsChanged:);
    _hudInput=[NSButton checkboxWithTitle:@"Ввод" target:self action:@selector(input:)];
    _hudInput.frame=NSMakeRect(156,13,80,26);
    _hudInput.toolTip=@"Передавать клавиши и мышь  ⌘K";
    NSButton *leave=[NSButton buttonWithTitle:@"Отключиться" target:self action:@selector(disconnect:)];
    leave.frame=NSMakeRect(473,8,135,34);
    leave.toolTip=@"Завершить сеанс  ⌘D";
    symbolButton(_hud,self,@selector(fullscreen:),@"arrow.up.left.and.arrow.down.right",@"На весь экран или обратно  ⌃⌘F",NSMakeRect(413,11,33,30));
    for (NSControl *item in @[_hudLimit,_hudInput,leave]) [_hud addSubview:item];
    for (NSView *sub in _hud.subviews) [sub setFrameOrigin:NSMakePoint(sub.frame.origin.x,sub.frame.origin.y+42)];
    fieldLabel(_hud,@"Битрейт при следующем подключении",NSMakeRect(22,13,317,22),13,NO);
    _hudRateLimit=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(333,9,145,32) pullsDown:NO];
    _hudRateLimit.accessibilityLabel=@"Битрейт следующего сеанса";
    _hudRateLimit.target=self; _hudRateLimit.action=@selector(optionsChanged:);
    for (NSMenuItem *item in _bitrate.itemArray) {
        [_hudRateLimit addItemWithTitle:item.title]; _hudRateLimit.lastItem.tag=item.tag;
    }
    [_hud addSubview:_hudRateLimit];
    symbolButton(_hud,self,@selector(showInputMenu:),@"keyboard",@"Ввести текст с Mac, сочетания и прокрутка",NSMakeRect(500,10,42,31));
    symbolButton(_hud,self,@selector(showDisplayMenu:),@"display.2",@"Перенести на дисплей  ⌃⌘M",NSMakeRect(555,10,42,31));
    for (NSView *sub in _hud.subviews) if (sub.frame.origin.y>=140)
        [sub setFrameOrigin:NSMakePoint(sub.frame.origin.x,sub.frame.origin.y+106)];
    for (int i=0;i<4;i++) {
        _pipeline[i]=fieldLabel(_hud,@"—",NSMakeRect(22,222-23*i,580,20),12,NO);
        _pipeline[i].font=[NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightRegular];
        _pipeline[i].maximumNumberOfLines=1;
        _pipeline[i].accessibilityLabel=@[@"Обработка на хосте и сборка кадра",@"Декодирование и Metal",
            @"Время на клиенте",@"Поступление кадров"] [i];
    }
}
- (void)fullscreen:(id)sender { [_window toggleFullScreen:nil]; }
- (void)panel:(id)sender {
    if (!_transportReady) return;
    [_screen releaseAll];
    if (_stripVisible) [self showStrip:NO pinned:NO];
    _showHUD=!_showHUD;
    _menuHUD.state=_showHUD;
    [self layout];
    if (!_management) [_window makeFirstResponder:_screen];
}
- (void)refreshColor {
    CAMetalLayer *layer=(CAMetalLayer *)_screen.layer;
    if ([layer isKindOfClass:CAMetalLayer.class]) RNApplySourceColor(layer,_sourceColor);
    NSScreen *display=_window.screen;
    NSString *name=display.colorSpace.localizedName ?: @"Системный профиль";
    _iccStatus.title=_sourceColor==RNUnmanaged ? @"Согласование цветов выключено" :
        [@"ICC дисплея · " stringByAppendingString:name];
    _iccStatus.toolTip=display.localizedName;
    for (NSMenuItem *item in _imageMenu.itemArray)
        if (item.action==@selector(sourceColor:)) item.state=item.tag==_sourceColor;
}
- (void)sourceColor:(NSMenuItem *)item {
    _sourceColor=RNValidSourceColor(item.tag);
    [_profiles update:@{@"SourceColor":@(_sourceColor)}];
    [self refreshColor];
}
- (void)applyImage {
    [self refreshColor];
    unsigned flags=_sharpness | (_betterChroma.state?256:0) | (RNWantsSpatial(_scaleMode)?RNSpatialFlag:0);
    [_video setImageFlags:flags];
    for (NSMenuItem *i in _imageMenu.itemArray) {
        if (i.action==@selector(scaleImage:)) i.state=i.tag==_scaleMode;
        if (i.action==@selector(sharpenImage:)) i.state=i.tag==_sharpness;
    }
    [self layout];
}
- (void)scaleImage:(NSMenuItem *)sender {
    _scaleMode=(unsigned)sender.tag;
    [_profiles update:@{@"ScaleMode":@(_scaleMode)}];
    [self applyImage];
}
- (void)sharpenImage:(NSMenuItem *)sender {
    _sharpness=(unsigned)sender.tag;
    [_profiles update:@{@"Sharpness":@(_sharpness)}];
    [self applyImage];
}
- (void)buildImageMenu:(NSMenu *)main {
    _imageMenu=[[NSMenu alloc] initWithTitle:@"Изображение"];
    [main addItemWithTitle:_imageMenu.title action:nil keyEquivalent:@""].submenu=_imageMenu;
    [_imageMenu addItem:[NSMenuItem sectionHeaderWithTitle:@"Масштаб на Mac"]];
    for (NSString *title in @[@"Вписать в окно",@"MetalFX · Авто Retina / 4K",@"Пиксель в пиксель · 1:1",@"MetalFX · До 4K"]) {
        NSMenuItem *item=[_imageMenu addItemWithTitle:title action:@selector(scaleImage:) keyEquivalent:@""];
        item.tag=_imageMenu.numberOfItems-2; item.target=self;
        item.toolTip=@[@"Fit · исходный рендер",@"Увеличивать по размеру окна в физических пикселях, до 3840 × 2160",
            @"Pixel Perfect · если кадр не помещается, он будет вписан целиком",
            @"Максимальный размер до 3840 × 2160 даже в маленьком окне. Сохраняет пропорции."][item.tag];
    }
    [_imageMenu addItem:NSMenuItem.separatorItem];
    [_imageMenu addItem:[NSMenuItem sectionHeaderWithTitle:@"Резкость текста"]];
    for (NSNumber *amount in @[@0,@25,@50,@75]) {
        NSString *title=amount.intValue ? [NSString stringWithFormat:@"Резкость · %@ %%",amount] : @"Резкость · выкл.";
        NSMenuItem *i=[_imageMenu addItemWithTitle:title action:@selector(sharpenImage:) keyEquivalent:@""];
        i.target=self; i.tag=amount.intValue;
        i.toolTip=@"Adaptive Sharpening · локальный контраст";
    }
    [_imageMenu addItem:NSMenuItem.separatorItem];
    _detail422=[_imageMenu addItemWithTitle:@"Уточнение текста 4:2:2" action:@selector(sessionPreference:) keyEquivalent:@""];
    _detail422.representedObject=@"Detail422"; _detail422.target=self;
    _detail422.toolTip=@"При подключении запросить цветные детали неподвижных участков. Нужна поддержка Prizma OS, прямой захват и масштаб 1:1.";
    _detailStatus=[_imageMenu addItemWithTitle:@"Основной поток 4:2:0" action:nil keyEquivalent:@""];
    _betterChroma=[_imageMenu addItemWithTitle:@"Восстановление цветовых границ" action:@selector(sessionPreference:) keyEquivalent:@""];
    _betterChroma.representedObject=@"BetterChroma"; _betterChroma.target=self;
    _betterChroma.toolTip=@"Chroma Upsampling · для 4:2:0 и 4:2:2";
    [_imageMenu addItem:NSMenuItem.separatorItem];
    [_imageMenu addItem:[NSMenuItem sectionHeaderWithTitle:@"Цвет источника"]];
    NSInteger tag=0;
    for (NSString *name in @[@"Рабочий стол · sRGB",@"Видео · Rec. 709",@"Без коррекции ICC"]) {
        NSMenuItem *item=[_imageMenu addItemWithTitle:name action:@selector(sourceColor:) keyEquivalent:@""];
        item.tag=tag++;
        item.target=self;
        item.toolTip=@[@"Согласовать цвета рабочего стола с профилем текущего монитора",
                       @"Для видеосигнала SDR с характеристикой Rec. 709",
                       @"Показать исходные значения RGB, как в Prizma 0.21"][item.tag];
    }
    _iccStatus=[_imageMenu addItemWithTitle:@"ICC дисплея" action:nil keyEquivalent:@""];
    [_imageMenu addItem:NSMenuItem.separatorItem];
    _imageStatus=[_imageMenu addItemWithTitle:@"Настройки сохраняются в профиле" action:nil keyEquivalent:@""];
}
- (void)collectCommands:(NSMenu *)menu items:(NSMutableArray *)items {
    for (NSMenuItem *item in menu.itemArray) {
        if (item.hidden || item.separatorItem) continue;
        if (item.submenu) [self collectCommands:item.submenu items:items];
        if (item.target==self && item.action && item.action!=@selector(commands:) && [self validateMenuItem:item])
            [items addObject:item];
    }
}
- (NSArray *)commandsForWindow {
    NSMutableArray *items=[NSMutableArray array];
    [self menuNeedsUpdate:_displayMenu];
    for (NSMenu *menu in @[_sessionMenu,_imageMenu,_inputMenu,_displayMenu,_pacingMenu])
        [self collectCommands:menu items:items];
    return items;
}
- (void)commands:(id)sender {
    if (_palette.panel.visible) { [_palette.panel close]; return; }
    if (NSApp.modalWindow || !_window.visible) return;
    NSArray *items=[self commandsForWindow];
    [_screen releaseAll];
    _palette=[[RNPalette alloc] initWithItems:items];
    __weak typeof(self) owner=self;
    Video *session=_video;
    [_palette showIn:_window action:^(NSMenuItem *item) {
        App *app=owner;
        if (!app || session!=app->_video || !NSApp.active) return;
        [app->_window makeKeyAndOrderFront:nil];
        if (app->_inSession && !app->_management && !app->_capture) [app->_window makeFirstResponder:app->_screen];
        if (item.menu && [app validateMenuItem:item]) [NSApp sendAction:item.action to:app from:item];
        else NSBeep();
    }];
}
- (void)diagnostics:(id)sender {
    if (_graphs.visible) { [_graphs orderOut:nil]; return; }
    if (!_graphs) {
        _graphs=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,720,550)
            styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskNonactivatingPanel
            backing:NSBackingStoreBuffered defer:NO];
        _graphs.title=@"Диагностика соединения";
        _graphs.releasedWhenClosed=NO;
        _graphs.hidesOnDeactivate=YES;
        _graphs.collectionBehavior=NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorMoveToActiveSpace;
        _graphs.contentView=_history;
        _graphs.floatingPanel=YES;
        _graphs.acceptsMouseMovedEvents=YES;
        [_graphs center];
    }
    [_graphs orderFront:nil];
}
- (void)layout {
    if (_changingRoot) return;
    BOOL full=(_window.styleMask & NSWindowStyleMaskFullScreen)!=0 && _inSession;
    CGSize size=_screen.videoSize;
    if (!size.width) return;
    BOOL solo=!_capture && !_management && _scaleMode!=2 && full && _fullReady && _mode==RNSurface && !_showHUD && !_stripVisible;
    if (solo!=(_window.contentView==_screen)) {
        _changingRoot=YES;
        [_screen releaseAll];
        if (solo) {
            _savedBackground=_window.backgroundColor;
            RNInstallSizedSurface(_window,_screen,size);
        } else {
            _window.contentView=_container;
            _window.backgroundColor=_savedBackground;
            _screen.autoresizingMask=NSViewNotSizable;
            _screen.layer.backgroundColor=NULL;
            [_container addSubview:_screen positioned:NSWindowBelow relativeTo:_home];
        }
        if (_inSession && !_management && !_capture) [_window makeFirstResponder:_screen];
        _changingRoot=NO;
    }
    NSSize s=_window.contentView.bounds.size;
    _capture.frame=_container.bounds;
    _management.frame=_container.bounds;
    [_management updateSession:_inSession pin:_pendingPIN];
    _bar.hidden=_capture || _management || !_inSession || full;
    _hud.hidden=_capture || _management || !_inSession || !_showHUD;
    _strip.hidden=_capture || _management || !_inSession || !_stripVisible;
    [_strip setFrameOrigin:NSMakePoint(round((s.width-704)/2),MAX(0,s.height-154))];
    [_hud setFrameOrigin:NSMakePoint(round((s.width-620)/2),MAX(4,s.height-330))];
    _home.hidden=_sidebar.hidden=_manage.hidden=_inSession || _management;
    _start.keyEquivalent=(_management || _capture) ? @"" : @"\r";
    if (!solo) _window.backgroundColor=_inSession ? NSColor.blackColor : NSColor.windowBackgroundColor;
    // Keep the Metal drawable live beneath the opaque device view.
    _screen.hidden=!_inSession;
    if (!solo) {
        CGFloat side=MIN(272,MAX(172,s.width-624));
        _sidebar.frame=NSMakeRect(0,0,side,s.height);
        _home.frame=NSMakeRect(side+round((s.width-side-600)/2),round((s.height-434)/2),600,434);
        _bar.frame=NSMakeRect(0,0,s.width,48);
        CGFloat edge=MIN(635,s.width-322);
        _stats.frame=NSMakeRect(76,12,edge-260,22);
        _copyButton.frame=NSMakeRect(edge-180,10,29,28);
        _pasteButton.frame=NSMakeRect(edge-147,10,29,28);
        _languageButton.frame=NSMakeRect(edge-113,8,68,32);
        _manageSession.frame=NSMakeRect(edge-37,10,29,28);
        CGFloat footer=full ? 0 : 48;
        NSRect bounds=NSMakeRect(0,footer,s.width,s.height-footer);
        NSRect fit=RNFitRect(bounds,size);
        _screen.frame=NSMakeRect(round(fit.origin.x),round(fit.origin.y),round(fit.size.width),round(fit.size.height));
        NSRect pixels=RNNativePixels(bounds,size,_window.backingScaleFactor);
        _fitsPixels=_scaleMode==2 && !NSIsEmptyRect(pixels);
        if (_fitsPixels) _screen.frame=pixels;
    }
    NSView *overlay=!_strip.hidden ? _strip : (!_hud.hidden ? _hud : nil);
    _screen.cursorExclusion=overlay ? [_screen convertRect:overlay.bounds fromView:overlay] : NSZeroRect;
    if (_lensOn) [self updateLens:_window.mouseLocationOutsideOfEventStream];
    CGSize drawable=size;
    if (RNWantsSpatial(_scaleMode) && (_scaleMode==RNUltraHD || !_window.inLiveResize))
        drawable=RNOutputSize(size,_screen.bounds.size,_window.backingScaleFactor,_scaleMode);
    _retina=!CGSizeEqualToSize(drawable,size);
    ((CAMetalLayer *)_screen.layer).drawableSize=drawable;
}
- (void)windowDidChangeBackingProperties:(NSNotification *)n { [self layout]; }
- (void)windowDidEndLiveResize:(NSNotification *)n { [self layout]; }
- (void)windowDidResize:(NSNotification *)n { [self layout]; }
- (RNLayoutSwitch)switchMethod {
    NSInteger mode=[_profiles integerForKey:@"LayoutShortcut"];
    if (!mode) mode=[_profiles integerForKey:@"TypingMethod"];
    return RNLayoutChord(mode).vk ? mode : RNWinSpace;
}
- (void)refreshLanguage {
    BOOL ru=[_profiles boolForKey:@"TypingRussian"];
    NSString *language=ru ? @"RU" : @"EN";
    RNLayoutSwitch method=self.switchMethod;
    _languageButton.title=_languageUnknown ? [language stringByAppendingString:@"?"] : language;
    _languageButton.toolTip=[NSString stringWithFormat:
        @"Сменить раскладку ПК  ⌘L  ·  %@\nПоказан ожидаемый язык. В меню «Ввод» можно уточнить текущий.",
        [_languageMenu itemWithTag:method].title];
    _languageButton.accessibilityLabel=[@"Раскладка ПК, ожидается " stringByAppendingString:language];
    for (NSMenuItem *item in _languageMenu.itemArray) {
        if (item.action==@selector(setLayoutMethod:)) item.state=item.tag==method;
        if (item.action==@selector(markLayout:)) item.state=!_languageUnknown && item.tag==(ru ? 11 : 10);
    }
    if (_stripVisible) [self syncStrip];
    _followMac.state=[_profiles boolForKey:@"FollowMacLayout"];
    _screen.followLanguage=_followMac.state==NSControlStateValueOn;
    _quickPaste.state=[_profiles boolForKey:@"QuickPaste"];
    _languageButton.enabled=_pasteButton.enabled=_screen.forwarding && !_screen.typing;
    _copyButton.enabled=_transportReady && !_management && !_screen.typing;
    _pasteButton.toolTip=_quickPaste.state ? @"Вставить строку с Mac  ⌘V   ·   С проверкой  ⇧⌘V" :
        @"Ввести текст с Mac…  ⇧⌘V";
    __weak App *owner=self;
    _screen.requestQuickPaste=nil;
    if (_quickPaste.state || !_screen.macShortcuts) {
        NSMenuItem *source=_quickPaste;
        _screen.requestQuickPaste=^{ [owner pasteFromMac:source]; };
    }
}
- (void)markLayout:(NSMenuItem *)sender {
    if (_screen.typing) return;
    [_profiles update:@{@"TypingRussian":@(sender.tag==11)}];
    _languageUnknown=NO;
    [self refreshLanguage];
}
- (void)setLayoutMethod:(NSMenuItem *)sender {
    if (_screen.typing || !RNLayoutChord(sender.tag).vk) return;
    [_profiles update:@{@"LayoutShortcut":@(sender.tag),@"TypingMethod":@(sender.tag)}];
    [self refreshLanguage];
}
- (void)changeLanguage:(id)sender {
    if (!_transportReady || _management || _capture || _screen.typing || !_screen.forwarding || NSApp.modalWindow) return;
    if (sender==_languageButton) [_window makeFirstResponder:_screen];
    if (![_screen active]) return;
    [_screen releaseAll];
    if (![_screen sendChord:RNLayoutChord(self.switchMethod)]) {
        _languageUnknown=YES;
        [self refreshLanguage];
        [_screen showBriefStatus:@"Не удалось сменить язык. Проверьте ПК"];
        return;
    }
    BOOL ru=![_profiles boolForKey:@"TypingRussian"];
    [_profiles update:@{@"TypingRussian":@(ru)}];
    [self refreshLanguage];
    [_screen showBriefStatus:[NSString stringWithFormat:@"Смена раскладки ПК   →   %@",
        _languageButton.title]];
}
- (void)macLanguageChanged:(NSNotification *)note {
    TISInputSourceRef source=TISCopyCurrentKeyboardInputSource();
    if (!source) return;
    NSArray *languages=(__bridge NSArray *)TISGetInputSourceProperty(source,kTISPropertyInputSourceLanguages);
    NSString *code=[languages.firstObject copy];
    CFRelease(source);
    [self followLanguage:code];
}
- (void)followLanguage:(NSString *)language {
    NSString *previous=_macLanguage;
    _macLanguage=([language isEqual:@"ru"] || [language isEqual:@"en"]) ? language : nil;
    if (!_macLanguage || !previous || [_macLanguage isEqual:previous] || !_followMac.state ||
        !_transportReady || ![_screen active] || _capture || _management || NSApp.modalWindow) return;
    if (_screen.typing) { [_screen cancelTyping]; return; }
    if (_languageUnknown) {
        [_screen showBriefStatus:@"Уточните язык ПК в меню «Ввод»"];
        return;
    }
    if ([_profiles boolForKey:@"TypingRussian"]!=[_macLanguage isEqual:@"ru"]) [self changeLanguage:nil];
}
- (void)installTextCommands {
    NSMenuItem *item=[_inputMenu addItemWithTitle:@"Скопировать текст с видео…" action:@selector(copyVideoText:) keyEquivalent:@"c"];
    item.target=self;
    item.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagShift;
    item.image=[NSImage imageWithSystemSymbolName:@"text.viewfinder" accessibilityDescription:nil];
    _quickPaste=[_inputMenu addItemWithTitle:@"Быстрая вставка строки с Mac по ⌘V" action:@selector(sessionPreference:) keyEquivalent:@""];
    _quickPaste.representedObject=@"QuickPaste";
    _quickPaste.target=self;
    _quickPaste.toolTip=@"Для одной строки без Enter. Сочетание заменяет удалённое Ctrl+V. Для подтверждения всегда доступно ⇧⌘V.";
    [_inputMenu addItem:NSMenuItem.separatorItem];
    item=[_inputMenu addItemWithTitle:@"Сменить раскладку ПК" action:@selector(changeLanguage:) keyEquivalent:@"l"];
    item.target=self;
    item.image=[NSImage imageWithSystemSymbolName:@"globe" accessibilityDescription:nil];
    _languageMenu=[[NSMenu alloc] initWithTitle:@"Раскладка ПК"];
    [_inputMenu addItemWithTitle:_languageMenu.title action:nil keyEquivalent:@""].submenu=_languageMenu;
    [_languageMenu addItem:[NSMenuItem sectionHeaderWithTitle:@"Уточнить язык без нажатий"]];
    for (NSInteger i=0;i<2;i++) {
        item=[_languageMenu addItemWithTitle:i ? @"Сейчас русский" : @"Сейчас английский" action:@selector(markLayout:) keyEquivalent:@""];
        item.tag=10+i;
        item.target=self;
    }
    [_languageMenu addItem:NSMenuItem.separatorItem];
    [_languageMenu addItem:[NSMenuItem sectionHeaderWithTitle:@"Сочетание для смены языка"]];
    for (NSInteger method=RNWinSpace;method<=RNCtrlSpace;method++) {
        item=[_languageMenu addItemWithTitle:@[@"Win + Пробел",@"Alt + Shift",@"Ctrl + Shift",@"Ctrl + Пробел"][method-1]
                              action:@selector(setLayoutMethod:) keyEquivalent:@""];
        item.tag=method;
        item.target=self;
    }
    [_languageMenu addItem:NSMenuItem.separatorItem];
    _followMac=[_languageMenu addItemWithTitle:@"Следовать за языком Mac" action:@selector(sessionPreference:) keyEquivalent:@""];
    _followMac.representedObject=@"FollowMacLayout";
    _followMac.target=self;
    _followMac.toolTip=@"Только в активном сеансе с двумя раскладками. Сначала укажите текущий язык ПК.";
    [_inputMenu addItem:NSMenuItem.separatorItem];
    [self macLanguageChanged:nil];
    [NSDistributedNotificationCenter.defaultCenter addObserver:self selector:@selector(macLanguageChanged:)
        name:(__bridge NSString *)kTISNotifySelectedKeyboardInputSourceChanged object:nil];
}
- (void)endCapture:(BOOL)copied {
    if (!_capture) return;
    [_video requestTextFrame:nil];
    [_capture invalidate];
    _capture=nil;
    BOOL resume=_captureInput && _transportReady && !_management && !_sleeping;
    _captureInput=NO;
    [self layout];
    if (resume) [self input:nil];
    if (_inSession && !_management && !_capture) [_window makeFirstResponder:_screen];
    if (copied) [_screen showBriefStatus:@"Текст скопирован на Mac"];
}
- (void)copyVideoText:(id)sender {
    if (_capture || _management || !_video || !_transportReady || !_inSession ||
        _transitioning || _screen.typing || NSApp.modalWindow || !_window.keyWindow) return;
    if (_stripVisible) [self showStrip:NO pinned:NO];
    _captureInput=_screen.forwarding;
    _screen.forwarding=NO;
    __weak App *owner=self;
    _capture=[[PZTextCapture alloc] initWithFrame:_container.bounds close:^(BOOL copied){ [owner endCapture:copied]; }];
    [self layout];
    [_container addSubview:_capture positioned:NSWindowAbove relativeTo:nil];
    [_window makeFirstResponder:_capture];
    __weak PZTextCapture *selection=_capture;
    [_video requestTextFrame:^(CVPixelBufferRef image){ [selection acceptFrame:image]; }];
}
- (void)installKeyboardCommands {
    _pasteMenu=[_inputMenu addItemWithTitle:@"Ввести текст с Mac…" action:@selector(pasteFromMac:) keyEquivalent:@"v"];
    _pasteMenu.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagShift;
    _pasteMenu.target=self;
    _pasteMenu.image=[NSImage imageWithSystemSymbolName:@"doc.on.clipboard" accessibilityDescription:nil];
    _pasteMenu.toolTip=@"Набрать текст из буфера Mac через клавиатуру RM10 после подтверждения.";
    [_inputMenu addItemWithTitle:@"Остановить ввод текста" action:@selector(stopTyping:) keyEquivalent:@""].target=self;
    [_inputMenu addItem:NSMenuItem.separatorItem];
    [self installTextCommands];
    _favoriteMenu=[[NSMenu alloc] initWithTitle:@"Избранные сочетания"];
    [_inputMenu addItemWithTitle:_favoriteMenu.title action:nil keyEquivalent:@""].submenu=_favoriteMenu;
    _bindings=[[NSMenu alloc] initWithTitle:@"Сочетания"];
    _bindingsItem=[_inputMenu addItemWithTitle:@"Сочетания" action:nil keyEquivalent:@""];
    _bindingsItem.submenu=_bindings;
    [_inputMenu addItemWithTitle:@"Настроить сочетания…" action:@selector(editKeys:) keyEquivalent:@""].target=self;
    [_inputMenu addItem:NSMenuItem.separatorItem];
}
- (void)loadKeyboardCommands {
    NSInteger stored=[_profiles integerForKey:@"KeySet"];
    RNKeySet set=stored==RNCitrixKeys ? RNCitrixKeys : stored==RNNoKeys ? RNNoKeys : RNAstraKeys;
    NSArray *names=@[@"Astra",@"Citrix",@"Выкл."];
    _screen.shortcutRows=RNRows(_profiles.settings,set);
    [self reloadFavorites];
    [_bindings removeAllItems];
    _bindingsItem.title=[@"Сочетания · " stringByAppendingString:names[set]];
    for (NSInteger i=0;i<3;i++) {
        NSMenuItem *select=[_bindings addItemWithTitle:names[i] action:@selector(selectKeySet:) keyEquivalent:@""];
        select.target=self;
        select.tag=i;
        select.state=set==i;
    }
    if (set==RNNoKeys) return;
    [_bindings addItem:NSMenuItem.separatorItem];
    [_bindings addItem:[NSMenuItem sectionHeaderWithTitle:@"Отправить на RM10"]];
    for (NSArray *row in _screen.shortcutRows) {
        unsigned source=[row[0] unsignedIntValue];
        if (!source) continue;
        NSString *equivalent=[NSString stringWithFormat:@"%c",source].lowercaseString;
        NSMenuItem *item=[_bindings addItemWithTitle:RNChordTitle(RNRowChord(row))
            action:@selector(runBinding:) keyEquivalent:equivalent];
        item.keyEquivalentModifierMask=NSEventModifierFlagOption|NSEventModifierFlagCommand;
        item.representedObject=row;
        item.target=self;
    }
}
- (void)selectKeySet:(NSMenuItem *)sender {
    if (sender.menu!=_bindings || _screen.typing || (_working && !_transportReady)) return;
    [_profiles update:@{@"KeySet":@(sender.tag)}];
    [self loadKeyboardCommands];
}
- (void)runBinding:(NSMenuItem *)sender {
    if (!_transportReady || _screen.typing || ![_screen.shortcutRows containsObject:sender.representedObject] ||
        ![_screen sendChord:RNRowChord(sender.representedObject)]) NSBeep();
}
- (void)editKeys:(id)sender {
    if ((_working && !_transportReady) || _screen.typing || NSApp.modalWindow) return;
    [_screen releaseAll];
    RNProfile profile=_profiles.active;
    RNShortcutEditor *editor=[[RNShortcutEditor alloc] initWithSettings:_profiles.settings
        profile:[_profilePicker labelForSegment:profile]];
    if ([editor.alert runModal]==NSAlertFirstButtonReturn && profile==_profiles.active && editor.alert.buttons.firstObject.enabled) {
        [_profiles update:editor.preferences];
        [self loadKeyboardCommands];
    }
    if (_transportReady && !_management && !_capture) [_window makeFirstResponder:_screen];
}
- (void)stopTyping:(id)sender { [_screen cancelTyping]; }
- (BOOL)restoreTypingFocus {
    if (!NSApp.active || !_window.visible || _window.miniaturized ||
        (NSApp.keyWindow && NSApp.keyWindow!=_window)) return NO;
    if (!_window.keyWindow) [_window makeKeyWindow];
    return _window.keyWindow && [_window makeFirstResponder:_screen];
}
- (void)pasteFromMac:(id)sender {
    if (sender==_pasteButton && _transportReady && _screen.forwarding && !_capture && !_management)
        [_window makeFirstResponder:_screen];
    if (_management || _capture || !_video || !_transportReady || _screen.typing || ![_screen active] || NSApp.modalWindow) return;
    Video *session=_video;
    [_screen releaseAll];
    // Never inspect the clipboard when validating a menu or monitoring input.
    NSPasteboard *board=NSPasteboard.generalPasteboard;
    NSInteger revision=board.changeCount;
    NSString *text=[board stringForType:NSPasteboardTypeString];
    if (session!=_video || !_transportReady || !_screen.forwarding || board.changeCount!=revision) return;
    NSMutableDictionary *settings=[_profiles.settings mutableCopy];
    if (!settings[@"TypingMethod"]) settings[@"TypingMethod"]=@(self.switchMethod);
    BOOL quick=(sender==_quickPaste || sender==_pasteButton) && _quickPaste.state && !_languageUnknown;
    if (quick && text.length && text.length<=RNTextLimit &&
        [text rangeOfCharacterFromSet:NSCharacterSet.newlineCharacterSet].location==NSNotFound &&
        [text rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location==NSNotFound &&
        ![board.types containsObject:@"org.nspasteboard.ConcealedType"] &&
        ![board.types containsObject:@"org.nspasteboard.TransientType"]) {
        RNTypingPlan *plan=[[RNTypingPlan alloc] initWithText:text russian:[settings[@"TypingRussian"] boolValue]
            method:[settings[@"TypingMethod"] integerValue] multiline:NO];
        if (plan.count && !plan.problem) {
            if (board.changeCount!=revision || session!=_video || !_transportReady || !_screen.forwarding ||
                ![_screen startTyping:plan rate:[settings[@"TypingRate"] integerValue]]) NSBeep();
            return;
        }
    }
    RNTypingDialog *dialog=[[RNTypingDialog alloc] initWithText:text
        host:[_profiles stringForKey:@"Host"] settings:settings];
    if ([dialog.alert runModal]!=NSAlertFirstButtonReturn || !dialog.plan.count) return;
    if (revision!=board.changeCount || session!=_video || !_transportReady || !_screen.forwarding ||
        ![self restoreTypingFocus]) {
        NSBeep();
        return;
    }
    NSDictionary *preferences=dialog.preferences;
    if ([_screen startTyping:dialog.plan rate:[preferences[@"TypingRate"] integerValue]]) {
        [_profiles update:preferences];
        if ([preferences[@"TypingMethod"] integerValue]) [_profiles update:@{@"LayoutShortcut":preferences[@"TypingMethod"]}];
        _languageUnknown=NO;
        [self refreshLanguage];
    } else NSBeep();
}
- (void)buildInputMenu:(NSMenu *)main {
    _inputMenu=[[NSMenu alloc] initWithTitle:@"Ввод"];
    [main addItemWithTitle:_inputMenu.title action:nil keyEquivalent:@""].submenu=_inputMenu;
    [self installKeyboardCommands];
    _macMenu=[_inputMenu addItemWithTitle:@"Сочетания ⌘ как Ctrl" action:@selector(sessionPreference:) keyEquivalent:@""];
    _macMenu.target=self;
    _macMenu.representedObject=@"MacShortcuts";
    _macMenu.toolTip=@"⌘A, C, V, X, Z, F и S · ⇧⌘Z для повтора. При быстрой вставке ⌘V использует текст с Mac.";
    _scrollMenu=[[NSMenu alloc] initWithTitle:@"Прокрутка"];
    [_inputMenu addItemWithTitle:_scrollMenu.title action:nil keyEquivalent:@""].submenu=_scrollMenu;
    for (NSNumber *n in @[@50,@100,@150,@200]) {
        NSMenuItem *item=[_scrollMenu addItemWithTitle:[NSString stringWithFormat:@"%@ %%",n]
            action:@selector(scrollSpeed:) keyEquivalent:@""];
        item.target=self;
        item.tag=n.integerValue;
    }
    [_scrollMenu addItem:NSMenuItem.separatorItem];
    for (NSArray *entry in @[@[@"ReverseScroll",@"Обратить направление"],@[@"NoMomentum",@"Без инерции трекпада"]]) {
        NSMenuItem *item=[_scrollMenu addItemWithTitle:entry[1] action:@selector(sessionPreference:) keyEquivalent:@""];
        item.target=self;
        item.representedObject=entry[0];
    }
    [_inputMenu addItem:NSMenuItem.separatorItem];
    [_inputMenu addItem:[NSMenuItem sectionHeaderWithTitle:@"Отправить на RM10"]];
    for (NSArray *entry in @[
        @[@(RNTaskSwitch),@"Alt + Tab"],@[@(RNTaskManager),@"Ctrl + Shift + Esc"],
        @[@(RNRemoteEnd),@"Ctrl + Alt + End"],@[@(RNRemoteDelete),@"Ctrl + Alt + Delete"],
        @[@(RNRemoteBreak),@"Ctrl + Alt + Pause"],
        @[@(RNShowDesktop),@"Win + D"],@[@(RNRemoteStart),@"Win"],
        @[@(RNLocalRelease),@"Отпустить клавиши и кнопки мыши"]]) {
        if ([entry[0] integerValue]==RNLocalRelease) [_inputMenu addItem:NSMenuItem.separatorItem];
        NSMenuItem *item=[_inputMenu addItemWithTitle:entry[1] action:@selector(remoteKeys:) keyEquivalent:@""];
        item.target=self;
        item.tag=[entry[0] integerValue];
    }
}
- (void)applyInputPreferences {
    RNProfiles *defaults=_profiles;
    _screen.macShortcuts=[defaults boolForKey:@"MacShortcuts"];
    [self refreshLanguage];
    _screen.invertScroll=[defaults boolForKey:@"ReverseScroll"];
    _screen.noMomentum=[defaults boolForKey:@"NoMomentum"];
    _screen.scrollPercent=[defaults integerForKey:@"ScrollPercent"];
}
- (void)remoteKeys:(NSMenuItem *)sender {
    if (!_transportReady || ![_screen remoteCommand:sender.tag]) NSBeep();
}
- (void)scrollSpeed:(NSMenuItem *)sender {
    NSInteger percent=RNScrollPercent(sender.tag);
    [_profiles update:@{@"ScrollPercent":@(percent)}];
    _screen.scrollPercent=percent;
    for (NSMenuItem *item in _scrollMenu.itemArray)
        if (item.action==@selector(scrollSpeed:)) item.state=item.tag==percent;
}
- (void)showInputMenu:(NSButton *)sender {
    if (_transportReady && !_management && !_capture) [_window makeFirstResponder:_screen];
    [_inputMenu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,0) inView:sender];
}
- (void)observeProfileChanges {
    BOOL on=_automatic.state && !_working && !_sleeping && !_quitting;
    if (!on && _routeWatch) {
        dispatch_source_cancel(_routeWatch);
        _routeWatch=nil;
    } else if (on && !_routeWatch) {
        __weak App *owner=self;
        _routeWatch=RNWatchPaths(^{ [owner profileEnvironmentChanged]; });
    }
    if (on) [self profileEnvironmentChanged];
}
- (void)profileEnvironmentChanged {
    // Coalesce bursts while macOS builds or removes the routes of a VPN.
    _autoPending=YES;
    _autoDue=nowUS()+350000;
}
- (void)applicationDidBecomeActive:(NSNotification *)note {
    [self profileEnvironmentChanged];
}
- (BOOL)externalAvailable {
    NSString *key=[_profiles settingsForProfile:RNExternal][@"SessionDisplay"];
    NSScreen *display=RNFindDisplay(key.length ? key : RNAutoExternal);
    NSNumber *number=display.deviceDescription[@"NSScreenNumber"];
    return number && !CGDisplayIsBuiltin(number.unsignedIntValue);
}
- (void)resolveProfile {
    if (_palette.panel.visible) { _autoPending=YES; return; }
    if (!_automatic.state || ![self canChangeProfile] || _sleeping || _quickTracking || _host.currentEditor) return;
    _autoPending=NO;
    // Use fixed destinations, not the selected profile's address. This
    // avoids oscillation when home and VPN have different private IPs.
    NSString *home=[_profiles settingsForProfile:RNHome][@"Host"] ?: _profiles.settings[@"Host"];
    NSString *vpn=[_profiles settingsForProfile:RNVPN][@"Host"] ?: home;
    NSString *homeInterface=nil,*vpnInterface=nil;
    RNPathKind homePath=RNPathForHost(home,&homeInterface);
    RNPathKind vpnPath=homePath;
    if ([home isEqual:vpn]) vpnInterface=homeInterface;
    else vpnPath=RNPathForHost(vpn,&vpnInterface);
    BOOL external=[self externalAvailable];
    RNProfile next=RNChooseProfile(_profiles.active,vpnPath,homePath,external);
    if (vpnPath==RNPathTunnel) _autoReason=[NSString stringWithFormat:@"Туннель %@",vpnInterface];
    else if (external) _autoReason=@"Внешний дисплей";
    else if (homePath==RNPathLocal) _autoReason=[NSString stringWithFormat:@"Локальная сеть · %@",homeInterface];
    else _autoReason=@"Сохранён последний профиль";
    if (next!=_profiles.active) {
        [_profiles select:next];
        [self loadProfile];
        _status.stringValue=RNSessionTip;
    }
    [self updateProfileLabels];
}
- (void)updateProfileLabels {
    BOOL automatic=_automatic.state==NSControlStateValueOn;
    _autoMenu.state=_quickAuto.state=automatic;
    _subtitle.stringValue=automatic && _autoReason.length ?
        [@"H.265   ·   " stringByAppendingString:_autoReason] :
        @"H.265   ·   Аппаратное декодирование";
    for (NSMenuItem *item in _quickMenu.itemArray)
        if (item.action==@selector(changeProfile:)) item.state=item.tag==_profiles.active;
    [self updateStatusIcon];
}
- (void)setAutomaticSelection:(BOOL)enabled {
    _automatic.state=enabled;
    [NSUserDefaults.standardUserDefaults setBool:enabled forKey:@"PrizmaAutomaticProfile"];
    _autoReason=nil;
    [self observeProfileChanges];
    if (enabled) [self resolveProfile];
    [self updateProfileLabels];
}
- (void)toggleAutomatic:(id)sender {
    BOOL enabled=[NSUserDefaults.standardUserDefaults boolForKey:@"PrizmaAutomaticProfile"];
    if (![self canChangeProfile] || ![_window makeFirstResponder:nil]) {
        _automatic.state=enabled;
        return;
    }
    [self setAutomaticSelection:!enabled];
}
- (BOOL)canChangeProfile {
    return !_management && _profilePicker.enabled && !_working && !_inSession && !_transportReady && !_recovering &&
        !_movingDisplay && !_transitioning && !_quitting && !NSApp.modalWindow;
}
- (void)changeProfile:(id)sender {
    NSInteger next=sender==_profilePicker ? _profilePicker.selectedSegment : [sender tag];
    if (![self canChangeProfile] || next<0 || next>=RNProfileCount) {
        _profilePicker.selectedSegment=_profiles.active;
        return;
    }
    // End the previous field editor before replacing its contents. Loading
    // settings never launches a connection or asks the board for a mode.
    if (![_window makeFirstResponder:nil]) {
        _profilePicker.selectedSegment=_profiles.active;
        return;
    }
    [self setAutomaticSelection:NO];
    if (next==_profiles.active) {
        [_window makeFirstResponder:_host.stringValue.length ? _start : _host];
        return;
    }
    [_profiles select:(RNProfile)next];
    [self loadProfile];
    _status.stringValue=RNSessionTip;
    [_window makeFirstResponder:_host.stringValue.length ? _start : _host];
}
- (void)loadProfile {
    _languageUnknown=!_profiles.settings[@"TypingRussian"];
    _host.stringValue=[_profiles stringForKey:@"Host"] ?: @"";
    [self applyProfile];
}
- (void)applyProfile {
    _sourceColor=RNValidSourceColor([_profiles integerForKey:@"SourceColor"]);
    _scaleMode=(unsigned)[_profiles integerForKey:@"ScaleMode"];
    if (_scaleMode>RNUltraHD) _scaleMode=RNRetinaAuto;
    _sharpness=(unsigned)[_profiles integerForKey:@"Sharpness"];
    if (_sharpness>75 || _sharpness%25) _sharpness=0;
    _detail422.state=[_profiles boolForKey:@"Detail422"];
    _betterChroma.state=[_profiles boolForKey:@"BetterChroma"];
    [self applyImage];
    _profilePicker.selectedSegment=_profiles.active;
    [self updateProfileLabels];
    for (NSMenuItem *item in _profileMenu.itemArray)
        if (item.action==@selector(changeProfile:)) item.state=item.tag==_profiles.active;
    [self refreshConnection];
    [_fps selectItemWithTag:RNDisplayFPS([_profiles integerForKey:@"DisplayFPS"])];
    [self refreshRates];
    _fullscreen.state=[_profiles boolForKey:@"EnterFullscreen"];
    _input.state=![_profiles boolForKey:@"ViewOnly"];
    [self input:nil];
    for (NSMenuItem *item in @[_recoveryMenu,_qualityMenu,_cursorMenu,_macMenu])
        item.state=[_profiles boolForKey:item.representedObject];
    _screen.localCursor=_cursorMenu.state;
    [self applyInputPreferences];
    [self loadKeyboardCommands];
    for (NSMenuItem *item in _scrollMenu.itemArray) {
        if (item.action==@selector(scrollSpeed:)) item.state=item.tag==_screen.scrollPercent;
        else if (item.representedObject) item.state=[_profiles boolForKey:item.representedObject];
    }
    NSMenuItem *pacing=[_pacingMenu itemWithTag:[_profiles integerForKey:@"Pacing"]];
    [self applyPacing:pacing ?: [_pacingMenu itemWithTag:RNImmediate]];
    [self displayLabel];
    [self updateOptions];
    [self resetDetail];
}
- (void)displayLabel {
    NSString *key=[_profiles stringForKey:@"SessionDisplay"];
    NSScreen *selected=RNFindDisplay(key);
    if ([key isEqual:RNAutoExternal] && !selected) {
        _displayButton.title=@"Выберите дисплей";
        _displayButton.toolTip=@"Подключите один внешний монитор или выберите дисплей вручную.";
        return;
    }
    _displayButton.title=selected.localizedName ?: (key.length ? @"Дисплей недоступен" : @"Текущий дисплей");
    _displayButton.toolTip=key.length && !selected ? @"Сеанс откроется на текущем дисплее. Выбор сохранён." :
        [NSString stringWithFormat:@"Дисплей для сеанса · %@",selected.localizedName ?: @"По расположению окна"];
}
- (void)menuNeedsUpdate:(NSMenu *)menu {
    if (menu==_quickMenu) { [self updateQuickMenu]; return; }
    if (menu!=_displayMenu) return;
    [menu removeAllItems];
    NSString *key=[_profiles stringForKey:@"SessionDisplay"];
    NSMenuItem *follow=[menu addItemWithTitle:@"По расположению окна" action:@selector(chooseDisplay:) keyEquivalent:@""];
    follow.state=!key.length;
    follow.target=self;
    follow.representedObject=@"";
    if (_profiles.active==RNExternal) {
        NSMenuItem *automatic=[menu addItemWithTitle:@"Внешний монитор автоматически"
            action:@selector(chooseDisplay:) keyEquivalent:@""];
        automatic.state=[key isEqual:RNAutoExternal];
        automatic.target=self;
        automatic.representedObject=RNAutoExternal;
        automatic.toolTip=@"При нескольких внешних мониторах выберите нужный в списке.";
    }
    if (key.length && ![key isEqual:RNAutoExternal] && !RNFindDisplay(key))
        [menu addItem:[NSMenuItem sectionHeaderWithTitle:@"Сохранённый дисплей отключён"]];
    [menu addItem:NSMenuItem.separatorItem];
    unsigned number=0;
    for (NSScreen *screen in NSScreen.screens) {
        NSString *identifier=RNDisplayKey(screen);
        if (!identifier) continue;
        NSString *title=[NSString stringWithFormat:@"%u. %@   ·   %.0f × %.0f",++number,
            screen.localizedName,screen.frame.size.width,screen.frame.size.height];
        NSMenuItem *item=[menu addItemWithTitle:title action:@selector(chooseDisplay:) keyEquivalent:@""];
        item.representedObject=identifier;
        item.target=self;
        item.state=[identifier isEqual:key];
        item.toolTip=@"Размер рабочего стола Mac в точках. Выбор не меняет сигнал HDMI.";
    }
    [menu addItem:NSMenuItem.separatorItem];
    NSMenuItem *next=[menu addItemWithTitle:@"Перенести на следующий дисплей" action:@selector(nextDisplay:) keyEquivalent:@"m"];
    next.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagControl;
    next.target=self;
}
- (void)showDisplayMenu:(NSButton *)sender {
    [_displayMenu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,0) inView:sender];
}
- (void)chooseDisplay:(NSMenuItem *)sender {
    NSString *key=sender.representedObject;
    if (_movingDisplay || _transitioning || ![key isKindOfClass:NSString.class]) return;
    if (key.length && ![key isEqual:RNAutoExternal] && !RNFindDisplay(key)) { NSBeep(); return; }
    [_profiles update:@{@"SessionDisplay":key}];
    [self displayLabel];
    [self profileEnvironmentChanged];
    if (!_working) [self updateMode];
    if (_transportReady) [self placeSession];
}
- (void)nextDisplay:(id)sender {
    NSArray<NSScreen *> *screens=NSScreen.screens;
    if (!_transportReady || screens.count<2 || _movingDisplay || _transitioning) return;
    NSUInteger i=[screens indexOfObject:_window.screen];
    NSString *key=RNDisplayKey(screens[i==NSNotFound?0:(i+1)%screens.count]);
    if (!key) return;
    [_profiles update:@{@"SessionDisplay":key}];
    [self displayLabel];
    [self placeSession];
}
- (void)moveWindowTo:(NSScreen *)display {
    if (!display || display==_window.screen) return;
    [_screen releaseAll];
    [_window setFrame:RNFitWindow(_window.frame,display.visibleFrame) display:YES animate:NO];
    [self layout];
    if (!_management) [_window makeFirstResponder:_screen];
}
- (void)placeSession {
    if (!_transportReady || _movingDisplay || _transitioning) return;
    NSScreen *target=RNFindDisplay([_profiles stringForKey:@"SessionDisplay"]);
    if (!target || target==_window.screen) return;
    if (_window.styleMask & NSWindowStyleMaskFullScreen) {
        [_screen releaseAll];
        _movingDisplay=YES;
        [_window toggleFullScreen:nil];
    } else [self moveWindowTo:target];
}
- (void)applicationDidChangeScreenParameters:(NSNotification *)n {
    [self profileEnvironmentChanged];
    [self displayLabel];
    [self refreshScreen];
}
- (void)windowDidChangeScreen:(NSNotification *)n {
    if (n.object==_window) [self refreshScreen];
}
- (void)windowDidChangeScreenProfile:(NSNotification *)n {
    if (n.object==_window) [self refreshColor];
}
- (void)refreshScreen {
    if (!_window) return;
    [self refreshColor];
    if (!_working) [self updateMode];
    if (_inSession) {
        [_screen releaseAll];
        [_video refreshDisplay:_window.screen];
    }
    [self layout];
}
- (void)windowWillEnterFullScreen:(NSNotification *)n { _transitioning=YES; }
- (void)windowDidEnterFullScreen:(NSNotification *)n {
    _transitioning=NO;
    _fullReady=YES;
    [self layout];
}
- (void)windowWillExitFullScreen:(NSNotification *)n {
    _transitioning=YES;
    _fullReady=NO;
    if (!_stripPinned) _stripVisible=NO;
    _nearEdge=NO; _hoverDue=_hideDue=0;
    [self layout];
}
- (void)windowDidFailToEnterFullScreen:(NSWindow *)w {
    _enteredForSession=_movingDisplay=_transitioning=_fullReady=NO;
    [self layout];
}
- (void)windowDidFailToExitFullScreen:(NSWindow *)w {
    _movingDisplay=_transitioning=NO;
    _fullReady=YES;
    [self layout];
}
- (void)windowDidExitFullScreen:(NSNotification *)n {
    _transitioning=_fullReady=NO;
    [self layout];
    if (!_movingDisplay) return;
    // AppKit cannot move a full-screen Space directly. Leave it once,
    // resolve the UUID afresh, and re-enter only in this live session.
    Video *owner=_video;
    dispatch_async(dispatch_get_main_queue(),^{
        if (!self->_movingDisplay || self->_video!=owner) return;
        self->_movingDisplay=NO;
        if (!self->_transportReady || self->_transitioning) return;
        NSScreen *target=RNFindDisplay([self->_profiles stringForKey:@"SessionDisplay"]);
        [self moveWindowTo:target];
        if (!(self->_window.styleMask&NSWindowStyleMaskFullScreen)) [self->_window toggleFullScreen:nil];
    });
}
- (void)windowDidBecomeKey:(NSNotification *)n {
    if (n.object==_window && _screen) {
        [_screen syncMouseCoalescing];
        [_window invalidateCursorRectsForView:_screen];
    }
}
- (void)windowDidResignKey:(NSNotification *)n {
    _hoverDue=_hideDue=0;
    _nearEdge=NO;
    if (_lensOn) [_video setLoupePoint:CGPointZero displayedSize:CGSizeZero];
    [_screen releaseAll];
    [NSEvent setMouseCoalescingEnabled:YES];
    if (_screen) [_window invalidateCursorRectsForView:_screen];
}
- (void)applicationDidResignActive:(NSNotification *)n {
    [_screen releaseAll];
    [NSEvent setMouseCoalescingEnabled:YES];
}
- (void)updateMode {
    if (!_inSession && _hint) {
        if (RNDisplayFPS(_fps.selectedTag)==120)
            _hint.stringValue=@"120 FPS запрашивает 1080p120 (профиль fhd120). Смена HDMI — в разделе «Устройство».";
        else if (_profiles.active==RNVPN)
            _hint.stringValue=@"Профиль VPN · используется текущий сигнал HDMI. Сетевое подключение управляется в macOS.";
        else
            _hint.stringValue=@"Используется текущий сигнал HDMI. Смена разрешения и режима — в разделе «Устройство».";
    }
}
- (void)updateOptions {
    unsigned fps=RNDisplayFPS(_fps.selectedTag), mbps=RNMbps(_bitrate.selectedTag);
    NSInteger preset=fps==60 && mbps==[self presetRate:1] ? 1 :
        fps==60 && mbps==[self presetRate:2] ? 2 : fps==30 && mbps==10 ? 3 :
        fps==60 && mbps==25 ? 4 : fps==60 && mbps==100 ? 5 : 0;
    [_preset selectItemWithTag:preset];
    [_strip.quality selectItemWithTag:preset];
    for (NSMenuItem *item in _presetMenu.itemArray) item.state=item.tag==preset;
    [_liveFPS selectItemWithTag:fps];
    [_hudLimit selectItemWithTag:fps];
    for (NSMenuItem *item in _fpsMenu.itemArray) item.state=item.tag==fps ? NSControlStateValueOn : NSControlStateValueOff;
    [_hudRateLimit selectItemWithTag:mbps];
    [self updateMode];
}
- (void)optionsChanged:(id)sender {
    if (sender==_preset) {
        NSInteger p=_preset.selectedTag;
        if (p>0) {
            [_fps selectItemWithTag:p==3?30:60];
            [_bitrate selectItemWithTag:[self presetRate:p]];
            _sharpness=(p==1 || p==5) ? 50 : (p==2 || p==4) ? 25 : 0;
            _betterChroma.state=p!=3;
            [_profiles update:@{@"Sharpness":@(_sharpness),@"BetterChroma":@(_betterChroma.state)}];
            [self applyImage];
            if (_transportReady) _network=(RNNetwork){0};
        }
    }
    if (sender==_liveFPS || sender==_hudLimit) [_fps selectItemWithTag:[sender selectedTag]];
    if ([sender isKindOfClass:NSMenuItem.class]) [_fps selectItemWithTag:[sender tag]];
    if (sender==_hudRateLimit) [_bitrate selectItemWithTag:_hudRateLimit.selectedTag];
    [self applyDetail];
    [_video setDisplayFPS:RNDisplayFPS(_fps.selectedTag)];
    [self updateMode];
    [_profiles update:@{@"DisplayFPS":@(RNDisplayFPS(_fps.selectedTag)),@"VideoMbps":@(RNMbps(_bitrate.selectedTag)),
        @"EnterFullscreen":@(_fullscreen.state==NSControlStateValueOn)}];
    if (!_inSession) _status.stringValue=RNSessionTip;
    [self updateOptions];
    if (_inSession && !_management && !_capture) [_window makeFirstResponder:_screen];
}
- (void)editingEnabled:(BOOL)enabled {
    _sidebar.enabled=enabled;
    [self refreshConnection];
    for (NSControl *control in @[_automatic,_profilePicker,_host,_verify,_start,_preset,_bitrate,_fps,_viewOnly,_fullscreen])
        control.enabled=enabled;
    [self observeProfileChanges];
    [self updateStatusIcon];
    [self updateMode];
}
- (void)selectPacing:(NSMenuItem *)item {
    if (_working || item.menu!=_pacingMenu) return;
    [self applyPacing:item];
    [_profiles update:@{@"Pacing":@(_mode)}];
}
- (void)applyPacing:(NSMenuItem *)item {
    _mode=item.tag;
    for (NSMenuItem *choice in _pacingMenu.itemArray)
        choice.state=choice==item ? NSControlStateValueOn : NSControlStateValueOff;
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if (_capture) return item.action==@selector(disconnect:) || item.action==@selector(stopFromMenu:);
    if (item.action==@selector(device:)) return !NSApp.modalWindow && !_transitioning && !_quitting &&
        (_management || [Control valid:[self deviceHost]]);
    if (_management) return item.action==@selector(showPrizma:) ||
        ((item.action==@selector(disconnect:) || item.action==@selector(stopFromMenu:)) &&
         (_inSession || _recovering) && !_window.attachedSheet);
    if (item==_detail422) return !_transitioning && !_screen.typing && (_transportReady || [self canChangeProfile]);
    if (item==_stripMenu || item==_lensMenu)
        return _transportReady && !_transitioning && !NSApp.modalWindow && (item!=_lensMenu || _video.hasLoupe);
    if (item.action==@selector(menuQuality:)) return _transportReady || [self canChangeProfile];
    if (item.action==@selector(favoriteKey:)) return !_screen.typing &&
        (!item.tag || item.state || self.favoriteKeys.count<3);
    if (item.action==@selector(addConnection:) || item.action==@selector(findConnection:))
        return [self canChangeProfile] && !_sleeping;
    if (item.action==@selector(commands:)) return _window.visible && !NSApp.modalWindow && !_transitioning;
    if (item.action==@selector(changeProfile:) || item.action==@selector(toggleAutomatic:)) return [self canChangeProfile];
    if (item.action==@selector(startFromMenu:)) return [self canChangeProfile] && _start.enabled && !_sleeping;
    if (item.action==@selector(stopFromMenu:)) return (_inSession || _recovering) && !NSApp.modalWindow;
    if (item.action==@selector(copyVideoText:)) return _inSession && _transportReady && !_screen.typing && !_transitioning;
    if (item==_quickPaste || item==_followMac || item.action==@selector(setLayoutMethod:) || item.action==@selector(markLayout:))
        return !_screen.typing && (!_working || _transportReady);
    if (item==_pasteMenu || item.action==@selector(changeLanguage:) || item.action==@selector(runBinding:))
        return _transportReady && !_screen.typing && [_screen active];
    if (item.action==@selector(stopTyping:)) return _screen.typing;
    if (item.action==@selector(selectKeySet:) || item.action==@selector(editKeys:))
        return (!_working || _transportReady) && !_screen.typing && !NSApp.modalWindow;
    if (item.action==@selector(remoteKeys:)) return _transportReady && [_screen active] &&
        (!_screen.typing || item.tag==RNLocalRelease);
    if (item.action==@selector(quickConnect:)) return !_working && _start.enabled;
    if (item.action==@selector(nextDisplay:))
        return _transportReady && NSScreen.screens.count>1 && !_movingDisplay && !_transitioning;
    if (item.action==@selector(chooseDisplay:)) return !_movingDisplay && !_transitioning;
    if (item==_menuHUD || item==_menuInput) return _transportReady;
    if (item.menu==_fpsMenu) return !_working || _inSession;
    if (item.action==@selector(disconnect:)) return _inSession || _recovering;
    return item.menu!=_pacingMenu || !_working;
}
- (void)input:(id)sender {
    if (sender==_menuInput) _input.state=!_input.state;
    if (sender==_hudInput) _input.state=_hudInput.state;
    if (sender==_viewOnly) _input.state=_viewOnly.state==NSControlStateValueOn ? NSControlStateValueOff : NSControlStateValueOn;
    _viewOnly.state=_input.state==NSControlStateValueOn ? NSControlStateValueOff : NSControlStateValueOn;
    if (sender) [_profiles update:@{@"ViewOnly":@(_viewOnly.state==NSControlStateValueOn)}];
    if (sender && _transportReady && _input.state)
        _window.title=@"Prizma   ·   Быстрая панель ⌘J   ·   Лупа ⌘G   ·   Статистика ⌘I";
    _menuInput.state=_hudInput.state=_input.state;
    _screen.forwarding=!_capture && !_management && _transportReady && _input.state==NSControlStateValueOn;
    [self refreshLanguage];
    if (_inSession && !_management && !_capture) [_window makeFirstResponder:_screen];
}
static NSString *distribution(RNMetric *m) {
    if (!m->count) return @"—";
    return [NSString stringWithFormat:@"%.1f/%.1f",RNPercentile(m,50),RNPercentile(m,95)];
}
- (void)resetDetail {
    _asked422=NO;
    setAdaptive(false);
    _detailStatus.title=_detail422.state ? @"Запрос при подключении" : @"Основной поток 4:2:0";
}
- (void)applyDetail {
    BOOL use=_asked422 && _detail422.state==NSControlStateValueOn;
    [_video setChroma:use ? RNAdaptive422 : RNBase];
    setAdaptive(use);
}
- (void)detailStats:(unsigned)enhanced shown:(unsigned)shown {
    BOOL wants=_detail422.state==NSControlStateValueOn;
    _hudColor.stringValue=@"HEVC · 4:2:0";
    if (!wants) {
        _detailStatus.title=_asked422 ? @"4:2:0 · уточнение выключено на Mac" : @"Основной поток 4:2:0";
    } else if (!_asked422) {
        _detailStatus.title=@"Запрос при переподключении";
    } else if (shown && enhanced) {
        _hudColor.stringValue=@"4:2:0 + детали 4:2:2";
        _detailStatus.title=[NSString stringWithFormat:@"Детали 4:2:2 · %u из %u кадров",MIN(shown,enhanced),shown];
    } else if (_requestMbps && _requestMbps<25) {
        _detailStatus.title=@"4:2:0 · для деталей нужно от 25 Мбит/с";
    } else {
        _detailStatus.title=@"4:2:0 · нет уточнённых участков";
    }
    _hudColor.toolTip=_detailStatus.title;
}
- (void)sessionPreference:(NSMenuItem *)sender {
    sender.state=!sender.state;
    [_profiles update:@{sender.representedObject:@(sender.state==NSControlStateValueOn)}];
    if (sender==_detail422) {
        if (_transportReady) {
            [self applyDetail];
            [self detailStats:0 shown:0];
            _noteUntil=0;
            [self syncStrip];
        } else [self resetDetail];
    }
    if (sender==_betterChroma) [self applyImage];
    if (sender==_cursorMenu) _screen.localCursor=sender.state;
    if (sender==_followMac) { _macLanguage=nil; [self macLanguageChanged:nil]; }
    if (sender==_macMenu || sender==_quickPaste || sender==_followMac || sender.menu==_scrollMenu) [self applyInputPreferences];
    if (sender==_qualityMenu && !sender.state) _network=(RNNetwork){0};
    if (sender==_recoveryMenu && !sender.state && _recovering) [self disconnect:nil];
}
- (void)powerChange:(NSNotification *)note {
    _sleeping=[note.name isEqual:NSWorkspaceWillSleepNotification];
    [self observeProfileChanges];
    if (_sleeping && (_transportReady || _recovering) && _recoveryMenu.state && !_cancelled)
        _wakePending=YES;
    if (!_sleeping && _wakePending && _recovering && _retryDue && !_cancelled) _retryDue=nowUS();
    if (_recovering) [self recoveryStatus];
    if (_sleeping && _transportReady) {
        [self resetTools];
        [self endCapture:NO];
        _wakeDisconnect=YES;
        _transportReady=NO;
        _screen.forwarding=NO;
        atomic_store(&stopping,true);
    }
}
- (BOOL)queueRecovery {
    if (_cancelled || _quitting || !_recoveryMenu.state || !_didConnect) return NO;
    unsigned delay=RNNextDelay(&_retry);
    if (!delay) return NO;
    _recovering=YES;
    [self updateStatusIcon];
    _retryDue=nowUS()+delay*1000000ull;
    _resumeInput=NO;
    _screen.forwarding=NO;
    _inSession=_transportReady=_showHUD=NO;
    [self resetTools];
    [self endCapture:NO];
    _menuHUD.state=NSControlStateValueOff;
    _movingDisplay=NO;
    [_palette.panel close];
    _control=nil;
    _history.status=@"Соединение прервано · ожидание восстановления";
    _imageStatus.title=@"Настройки сохраняются в профиле";
    [self resetDetail];
    _video=nil;
    _input.state=NSControlStateValueOff;
    [self input:nil];
    _start.enabled=YES;
    _start.title=@"Отменить";
    [self recoveryStatus];
    [self layout];
    return YES;
}
- (void)refresh:(id)sender {
    if (_automatic.state && !_working && !_sleeping && nowUS()>=_autoDue) {
        if (_autoPending || !_routeWatch) [self resolveProfile];
        if (!_routeWatch) _autoDue=nowUS()+10000000; // route events unavailable
    }
    if (_recovering && _retryDue) [self recoveryStatus];
    if (_retryDue && !_sleeping && nowUS()>=_retryDue) {
        _retryDue=0;
        _working=NO;
        [self connect:nil];
        return;
    }
    if (!_transportReady) return;
    RNBucket b={0};
    [_video takeBucket:&b];
    if (RNSilent(&_retry,b.arrived!=0) && _recoveryMenu.state) {
        _transportReady=NO;
        _screen.forwarding=NO;
        _status.stringValue=@"Нет кадров. Завершаю соединение…";
        atomic_store(&stopping,true);
        return;
    }
    unsigned frames=b.shown;
    [self detailStats:b.detailed shown:b.shown];
    unsigned gpu=atomic_exchange(&completed,0);
    BOOL shown=frames!=0;
    if (!shown) frames=gpu;
    double t=nowUS()/1e6,dt=MAX(.001,t-_last);
    double rate=[_video takeBytes]*8.0/1e6/dt;
    NSString *format=RNSizeTitle(_screen.videoSize);
    _stats.stringValue=frames ? [NSString stringWithFormat:@"%.1f %@   ·   %.1f Мбит/с",
        frames/dt,shown?@"FPS":@"GPU/с",rate] : @"Ожидание кадра…";
    if (frames && NSWidth(_stats.frame)<170)
        _stats.stringValue=[NSString stringWithFormat:@"%.1f %@",frames/dt,shown?@"FPS":@"GPU/с"];
    else if (frames && NSWidth(_stats.frame)>=265)
        _stats.stringValue=[NSString stringWithFormat:@"%@   %@",format,_stats.stringValue];
    _languageButton.enabled=_pasteButton.enabled=_screen.forwarding && !_screen.typing;
    _copyButton.enabled=!_screen.typing;
    _stats.toolTip=[NSString stringWithFormat:@"H.265 · %@ · %.1f Мбит/с · Запрошено %u Мбит/с",format,rate,_requestMbps];
    _hudSource.stringValue=[NSString stringWithFormat:@"RM10 HDMI   ·   %@",format];
    _hudFPS.stringValue=frames ? [NSString stringWithFormat:@"%.1f %@",frames/dt,shown?@"FPS":@"GPU/с"] : @"—";
    _hudRate.stringValue=[NSString stringWithFormat:@"%.1f Мбит/с",rate];
    double delay=[_video takePresentationMS];
    _hudTime.stringValue=delay>0 ? [NSString stringWithFormat:@"%.1f мс",delay] : @"—";
    uint32_t rtt=0,variance=0;
    // Both session callbacks run synchronously on this queue. Never
    // query ENet after the worker starts tearing down its mutex.
    _hudRTT.stringValue=LiGetEstimatedRttInfo(&rtt,&variance) ? [NSString stringWithFormat:@"%u мс",rtt] : @"—";
    BOOL rttOK=![_hudRTT.stringValue isEqual:@"—"];
    double client=RNPercentile(&b.stages[RNClient],95);
    NSString *rateStatus=[NSString stringWithFormat:@"Prizma OS · запрос до %u Мбит/с",_requestMbps];
    _history.status=rateStatus;
    CGSize output=((CAMetalLayer *)_screen.layer).drawableSize;
    NSString *detail=[NSString stringWithFormat:@"%@ · %.0f × %.0f",
        _video.spatialActive?@"MetalFX":@"Обычное увеличение",output.width,output.height];
    _imageStatus.title=_scaleMode==2 ? (_fitsPixels?@"Масштаб 1:1":@"Вписано · увеличьте окно для 1:1") :
        RNWantsSpatial(_scaleMode) ? (_retina ? detail :
                        @"Вписано · увеличение не требуется") : @"По размеру окна";
    _stats.toolTip=[NSString stringWithFormat:@"%@\n%@\n%@\n%@",_stats.toolTip,_history.status,_imageStatus.title,_detailStatus.title];
    if (_stripVisible) [self syncStrip];
    [_history append:(RNSample){t,{rttOK?(double)rtt:-1,rttOK?(double)variance:-1,b.gaps,
        RNPercentile(&b.stages[RNDecode],95),RNPercentile(&b.stages[RNGPU],95),RNPercentile(&b.stages[RNShown],95),
        b.arrived/dt,shown?frames/dt:-1,rate}}];
    unsigned rttExtra=0;
    if (rttOK) {
        if (!_rttFloor || rtt<_rttFloor) _rttFloor=rtt;
        rttExtra=rtt>_rttFloor ? rtt-_rttFloor : 0;
    }
    BOOL networkPressure=b.gaps>=2 || (rttOK && (rttExtra>=25 || variance>15));
    BOOL healthy=b.arrived>0 && client>=0 && client<8 && !b.gaps && b.stalls<4 && (!rttOK || (rttExtra<10 && variance<10));
    RNNetworkStep(&_network,_qualityMenu.state,networkPressure,healthy,_requestMbps);
    _pipeline[0].stringValue=[NSString stringWithFormat:@"мс · p50/p95     RM10 %@     Сборка пакетов %@",distribution(&b.stages[RNHost]),distribution(&b.stages[RNAssembly])];
    _pipeline[0].toolTip=@"RM10 от метки источника до пакетизации. Сборка от первого пакета кадра до готовности декодера. RTT измеряется отдельно.";
    _pipeline[1].stringValue=[NSString stringWithFormat:@"Декодер %@     Очередь Metal %@     GPU %@",distribution(&b.stages[RNDecode]),distribution(&b.stages[RNQueue]),distribution(&b.stages[RNGPU])];
    NSString *spread=rttOK ? [NSString stringWithFormat:@"%u мс",variance] : @"—";
    _pipeline[2].stringValue=[NSString stringWithFormat:@"Приём → GPU %@    Приём → показ %@    Разброс RTT %@",distribution(&b.stages[RNClient]),distribution(&b.stages[RNShown]),spread];
    _pipeline[3].stringValue=[NSString stringWithFormat:@"Вход %.1f FPS    Пропуски %u    Паузы >25 мс %u    %@",b.arrived/dt,b.gaps,b.stalls,
        _qualityMenu.state?@"Автокачество":@"Вручную"];
    _last=t;
}
- (void)disconnect:(id)sender {
    _rejoinRequested=NO;
    _cancelled=YES;
    if (_retryDue) {
        _retryDue=0;
        [self finish:@"Восстановление отменено"];
        return;
    }
    _transportReady=NO;
    [self endCapture:NO];
    _screen.forwarding=NO;
    atomic_store(&stopping,true);
}
- (void)finish:(NSString *)text {
    _inSession=_working=_transportReady=_showHUD=NO;
    [self endCapture:NO];
    _wakePending=_recovering=_didConnect=_wakeDisconnect=NO;
    _input.state=![_profiles boolForKey:@"ViewOnly"];
    [self input:nil];
    _retryDue=0;
    _menuHUD.state=NSControlStateValueOff;
    _window.title=@"Prizma";
    [self resetTools];
    _screen.forwarding=NO;
    _movingDisplay=NO;
    [_palette.panel close];
    _control=nil;
    _history.status=@"Сеанс завершён · последние измерения";
    _imageStatus.title=@"Настройки сохраняются в профиле";
    [self resetDetail];
    _video=nil;
    [self editingEnabled:YES];
    BOOL rejoin=_rejoinRequested && !_quitting && !_sleeping;
    _rejoinRequested=NO;
    if (rejoin) {
        _network=(RNNetwork){0};
        _retry=(RNReconnectState){0};
        _recovering=_didConnect=YES;
        _input.state=NSControlStateValueOff;
        [self input:nil];
        [self connect:nil];
        return;
    }
    if (!_transitioning && _enteredForSession && (_window.styleMask & NSWindowStyleMaskFullScreen)) [_window toggleFullScreen:nil];
    _enteredForSession=NO;
    _start.title=@"Подключиться";
    _status.stringValue=text;
    [self layout];
    if (!_management) [_window makeFirstResponder:_start];
    if (_quitting) [NSApp replyToApplicationShouldTerminate:YES];
}
- (NSString *)deviceHost {
    return [_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
}
- (void)device:(id)sender {
    if (_capture || _quitting || NSApp.modalWindow || _window.attachedSheet) return;
    if (!_window.visible || _window.miniaturized || NSApp.hidden || sender==_quickDevice) [self showPrizma:nil];
    if (_management) {
        [_management stop];
        [_management removeFromSuperview];
        _management=nil;
        _deviceMenu.title=_quickDevice.title=@"Управление устройством";
        [self layout];
        if (_resumeInput && _transportReady && !_sleeping) [self input:nil];
        _resumeInput=NO;
        if (_inSession) [_window makeFirstResponder:_screen];
        else if (_start.enabled) [_window makeFirstResponder:_start];
        [self profileEnvironmentChanged];
        return;
    }
    NSString *host=[self deviceHost];
    if (![Control valid:host]) { [_window makeFirstResponder:_host]; return; }
    if (_stripVisible) [self showStrip:NO pinned:NO];
    _resumeInput=_transportReady && _screen.forwarding;
    _screen.forwarding=NO;
    [_window makeFirstResponder:nil];
    __weak App *owner=self;
    _management=[[PZDevicePane alloc] initWithFrame:_container.bounds host:host back:^{ [owner device:nil]; }];
    _deviceMenu.title=_quickDevice.title=@"Вернуться из управления";
    [self layout];
    [_container addSubview:_management positioned:NSWindowAbove relativeTo:nil];
    [_management start];
}
- (void)refreshConnection {
    NSString *host=[_profiles stringForKey:@"Host"];
    _manage.enabled=[Control valid:host];
    PRConnection *item=[_profiles connectionForHost:host];
    [_sidebar highlight:host];
    _heading.stringValue=item.name.length ? item.name : @"Prizma";
    _heading.toolTip=_heading.stringValue;
    _favorite.hidden=_editConnection.hidden=!item;
    _saveConnection.hidden=item!=nil;
    _favorite.enabled=_editConnection.enabled=_sidebar.enabled;
    _saveConnection.enabled=_sidebar.enabled && [Control valid:host];
    _favorite.toolTip=_favorite.accessibilityLabel=item.favorite ? @"Убрать из избранного" : @"В избранное";
    _favorite.image=[NSImage imageWithSystemSymbolName:item.favorite ? @"star.fill" : @"star" accessibilityDescription:_favorite.toolTip];
    _favorite.contentTintColor=item.favorite ? NSColor.systemOrangeColor : NSColor.secondaryLabelColor;
}
- (void)connectionAction:(RNConnectionAction)action item:(PRConnection *)item {
    if (![self canChangeProfile] || _sleeping || ![_window makeFirstResponder:nil]) return;
    if (action!=RNAddHost && !item) return;
    if (action==RNOpenHost || action==RNInspectHost) {
        if (![_profiles selectConnection:item]) {
            [_sidebar reload:_profiles.connections];
            _status.stringValue=@"Подключение изменилось. Выберите его заново.";
            return;
        }
        // Pin the requested IP before route selection. A change of profile can
        // change the stream settings, but must never redirect this click.
        [self loadProfile];
        [self resolveProfile];
        [_window makeFirstResponder:_start];
        _status.stringValue=RNSessionTip;
        if (action==RNOpenHost && _start.enabled) [self connect:nil];
        return;
    }
    if (action==RNFavoriteHost) {
        PRConnection *draft=[item copy];
        draft.favorite=!item.favorite;
        NSString *error=[_profiles saveConnection:draft replacing:item];
        [_sidebar reload:_profiles.connections];
        [self refreshConnection];
        if (error) _status.stringValue=error;
        return;
    }
    if (action==RNRemoveHost) {
        NSAlert *confirm=[NSAlert new];
        confirm.messageText=[NSString stringWithFormat:@"Убрать «%@» из списка?",item.title];
        confirm.informativeText=[NSString stringWithFormat:
            @"Настройки видео и звука для %@ будут удалены на этом Mac. Сопряжение сохранится.",item.host];
        [confirm addButtonWithTitle:@"Отмена"];
        [confirm addButtonWithTitle:@"Убрать"].hasDestructiveAction=YES;
        if ([confirm runModal]!=NSAlertSecondButtonReturn || ![self canChangeProfile]) return;
        BOOL removed=[_profiles removeConnection:item];
        [_sidebar reload:_profiles.connections];
        [self loadProfile];
        _status.stringValue=removed ? @"Подключение удалено из списка. Сопряжение сохранено." :
            @"Подключение изменилось. Выберите его заново.";
        return;
    }
    NSString *host=[_profiles stringForKey:@"Host"];
    NSString *address=[_profiles connectionForHost:host] ? nil : host;
    RNConnectionEditor *editor=[[RNConnectionEditor alloc] initWithConnection:item address:address];
    while ([self canChangeProfile]) {
        NSModalResponse reply=[editor.alert runModal];
        if (reply==NSAlertThirdButtonReturn && item) {
            [self connectionAction:RNRemoveHost item:item];
            return;
        }
        if (reply!=NSAlertFirstButtonReturn || ![self canChangeProfile]) return;
        PRConnection *draft=editor.draft;
        NSString *error=[_profiles saveConnection:draft replacing:item];
        if (error) { [editor showError:error]; continue; }
        [_sidebar reload:_profiles.connections];
        [self connectionAction:RNInspectHost item:draft];
        [_sidebar reveal:draft.host];
        return;
    }
}
- (void)addConnection:(id)sender {
    if (![self canChangeProfile]) return;
    if (!_window.visible || _window.miniaturized) [self showPrizma:nil];
    [self connectionAction:RNAddHost item:nil];
}
- (void)findConnection:(id)sender {
    if (![self canChangeProfile]) return;
    if (!_window.visible || _window.miniaturized) [self showPrizma:nil];
    [_sidebar focusSearch];
}
- (void)changeConnection:(NSButton *)sender {
    PRConnection *item=[_profiles connectionForHost:[_profiles stringForKey:@"Host"]];
    [self connectionAction:sender==_favorite ? RNFavoriteHost : RNEditHost item:item];
}
- (void)controlTextDidChange:(NSNotification *)note {
    if (note.object!=_host) return;
    _status.stringValue=@"";
    NSString *ip=[_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    // Never persist arbitrary text pasted into the address field.
    NSString *old=[_profiles stringForKey:@"Host"];
    [_profiles update:@{@"Host":[Control valid:ip] ? ip : @""}];
    // A manually entered saved IP must restore its settings without replacing
    // the field editor's text or moving the insertion point.
    if ((old.length && ![old isEqual:ip]) || [_profiles connectionForHost:ip]) [self applyProfile];
    else [self refreshConnection];
    [self profileEnvironmentChanged];
}
- (void)verify:(id)sender {
    if (_working || _management) return;
    NSString *ip=[_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    Control *control=PZControl(ip,NSUserDefaults.standardUserDefaults);
    if (!control) { _status.stringValue=@"Укажите локальный IPv4-адрес RM10"; return; }
    if (!control.paired) { _status.stringValue=@"Для этого адреса ещё нет сопряжения. Нажмите «Подключиться»."; return; }
    _working=YES;
    [self editingEnabled:NO];
    _status.stringValue=@"Проверяю сопряжение и доступность RM10 HDMI…";
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            BOOL ok=[control check];
            dispatch_async(dispatch_get_main_queue(),^{
                NSString *message=control.occupied ? @"RM10 на связи. Уже идёт другой сеанс." :
                    @"RM10 свободен. Сопряжение и сертификат проверены.";
                [self finish:ok ? message : (control.problem ?: @"Приложение RM10 HDMI недоступно")];
            });
        }
    });
}
- (void)quickConnect:(id)sender {
    if (!_management && !_working && _start.enabled) [self connect:sender];
}
- (void)connect:(id)sender {
    if (_management && !_recovering && sender) return;
    if (_working) { if (_recovering) [self disconnect:nil]; return; }
    BOOL resume=_recovering;
    if (!resume) {
        _retry=(RNReconnectState){0};
        _network=(RNNetwork){0};
        _didConnect=NO;
    }
    _cancelled=_wakeDisconnect=NO;
    NSString *ip=[_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    Control *c=PZControl(ip,NSUserDefaults.standardUserDefaults);
    if (!c) { _status.stringValue=@"Укажите локальный IPv4-адрес RM10"; return; }
    NSString *pin=nil;
    BOOL openAccess=NO;
    c.wantsAudio=NO;
    if (resume && !c.paired) { [self finish:@"Для восстановления требуется прежнее сопряжение"]; return; }
    if (!c.paired) {
        char *digits=LiGeneratePairingPin();
        if (!digits) return;
        pin=@(digits);
        LiFreePairingPin(digits);
        NSAlert *a=[NSAlert new];
        a.messageText=[NSString stringWithFormat:@"Сопряжение с %@  ·  %@",ip,pin];
        a.informativeText=@"Введите PIN на экране RM10 или в разделе «Доступ» панели устройства. На ввод есть 45 секунд.";
        [a addButtonWithTitle:@"На экране RM10"];
        [a addButtonWithTitle:@"Отмена"];
        [a addButtonWithTitle:@"В панели"];
        NSModalResponse response=[a runModal];
        if (response!=NSAlertFirstButtonReturn && response!=NSAlertThirdButtonReturn) return;
        openAccess=response==NSAlertThirdButtonReturn;
    }
    [_profiles update:@{@"Host":ip}];
    // Always use the active HDMI signal reported by Prizma OS.
    NSString *mode=@"auto";
    unsigned mbps=RNRecoveryRate(&_network,RNMbps(_bitrate.selectedTag),resume && _qualityMenu.state);
    for (NSNumber *value in @[@150,@120,@100,@80,@60,@50,@40,@30,@25,@20,@10]) {
        if (value.unsignedIntValue<=mbps) { mbps=value.unsignedIntValue; break; }
    }
    _requestMbps=mbps;
    unsigned reqFPS=RNDisplayFPS(_fps.selectedTag);
    _screen.videoSize=reqFPS==120 ? CGSizeMake(1920,1080) : RNSize(mode);
    _screen.wantsLayer=NO;
    _screen.layer=[CAMetalLayer layer];
    _screen.wantsLayer=YES;
    [self layout];
    Video *v=[[Video alloc] initWithLayer:(CAMetalLayer *)_screen.layer
        policy:_mode];
    if (!v) { [self finish:@"Не удалось запустить Metal"]; return; }
    _video=v;
    [self applyImage];
    v.pointerScreen=_screen;
    c.wantsDetail422=_asked422=(_detail422.state==NSControlStateValueOn);
    [self applyDetail];
    [v setDisplayFPS:reqFPS];
    __weak Video *active=v;
    v.sizeChanged=^(CGSize size){
        if (!active || self->_video!=active) return;
        self->_screen.videoSize=size;
        [self updateMode];
        [self layout];
    };
    _working=YES;
    [self editingEnabled:NO];
    _start.title=resume ? @"Отменить" : @"Подключение…";
    if (resume) _start.enabled=YES;
    _status.stringValue=@"Проверяю RM10 HDMI";
    _pendingPIN=pin;
    if (resume) [self recoveryStatus];
    if (pin) _status.stringValue=[NSString stringWithFormat:@"Введите PIN %@ на экране RM10 или в разделе «Доступ».",pin];
    if (openAccess) [self device:nil];
    atomic_store(&stopping,false);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            BOOL ready=c.paired || [c pair:pin];
            if (pin) dispatch_async(dispatch_get_main_queue(),^{
                self->_pendingPIN=nil;
                [self->_management updateSession:self->_inSession pin:nil];
                self->_status.stringValue=ready ? @"Сопряжение сохранено" : @"Сопряжение не удалось";
            });
            NSDictionary *cfg=ready && !atomic_load(&stopping) ? [c launchMode:mode mbps:mbps fps:reqFPS] : nil;
            if (cfg) {
                NSMutableDictionary *m=[cfg mutableCopy];
                m[@"vpn"]=@(_profiles.active==RNVPN);
                cfg=m;
            }
            __block BOOL online=NO;
            int rc=cfg ? play(v,cfg,^{
                if (atomic_load(&stopping)) return;
                online=YES;
                if (!resume) {
                    [self->_profiles didConnect:ip];
                    [self->_sidebar reload:self->_profiles.connections];
                    [self refreshConnection];
                }
                self->_recovering=NO;
                self->_didConnect=YES;
                for (int i=0;i<4;i++) self->_pipeline[i].stringValue=@"—";
                if (!resume) [self->_history reset];
                self->_control=c;
                self->_inSession=self->_transportReady=YES;
                [self updateStatusIcon];
                self->_window.title=@"Prizma   ·   Быстрая панель ⌘J   ·   Лупа ⌘G   ·   Статистика ⌘I";
                self->_hudSource.stringValue=@"RM10 HDMI";
                [self detailStats:0 shown:0];
                self->_hudFPS.stringValue=self->_hudRate.stringValue=self->_hudRTT.stringValue=self->_hudTime.stringValue=@"—";
                [v takePresentationMS];
                self->_last=nowUS()/1e6;
                self->_rttFloor=0;
                atomic_store(&presented,0); atomic_store(&applied,0);
                atomic_store(&completed,0); atomic_store(&colored,0);
                [v takeBytes];
                self->_stats.stringValue=@"H.265    Ожидание кадра…";
                [self updateMode];
                [self layout];
                if (self->_management) self->_resumeInput=!resume && self->_input.state==NSControlStateValueOn;
                if (resume) {
                    self->_screen.forwarding=NO;
                    NSString *message=self->_wakePending ? @"После сна · видео восстановлено" : @"Связь восстановлена";
                    self->_wakePending=NO;
                    self->_window.title=[NSString stringWithFormat:@"Prizma   ·   %@   ·   ⌘K для включения ввода",message];
                    [self->_screen showBriefStatus:@"Видео восстановлено   ·   ⌘K для ввода"];
                    [self refreshLanguage];
                } else [self input:nil];
                if (!resume) [self placeSession];
                if (!self->_transitioning && !self->_movingDisplay && self->_fullscreen.state==NSControlStateValueOn &&
                    !(self->_window.styleMask & NSWindowStyleMaskFullScreen)) {
                    self->_enteredForSession=YES;
                    [self->_window toggleFullScreen:nil];
                }
            },^{ self->_transportReady=NO; [self endCapture:NO]; self->_screen.forwarding=NO; self->_control=nil; }) : 21;
            // /cancel on this server is global. After loss of ownership the
            // server expires the transport; never cancel a later viewer.
            __block BOOL interrupted=NO;
            dispatch_sync(dispatch_get_main_queue(),^{ interrupted=self->_wakeDisconnect || !self->_cancelled; });
            if (RNCanClose(cfg!=nil,online,interrupted,rc)) [c close];
            dispatch_async(dispatch_get_main_queue(),^{
                BOOL lost=online || (resume && (c.transientFailure || rc==22));
                if (resume && self->_wakePending && (self->_sleeping || c.occupied) && [self queueRecovery]) return;
                if (lost && !c.occupied && [self queueRecovery]) return;
                [self finish:c.problem ?: (c.occupied ? @"RM10 занят другим сеансом" :
                    rc ? @"Ошибка запуска или потеря соединения" : @"Сеанс завершён")];
            });
        }
    });
}
- (void)applicationWillTerminate:(NSNotification *)notification {
    if (_mouseMonitor) [NSEvent removeMonitor:_mouseMonitor];
    [_stripTimer invalidate];
    [_management stop];
    [_capture invalidate];
    [NSDistributedNotificationCenter.defaultCenter removeObserver:self];
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
    if (!_working || _retryDue) { _retryDue=0; return NSTerminateNow; }
    _quitting=YES;
    [self disconnect:nil];
    return NSTerminateLater;
}
- (void)buildQuickMenu:(NSArray<NSString *> *)names {
    _quickMenu=[[NSMenu alloc] initWithTitle:@"Prizma"];
    _quickMenu.delegate=self;
    _quickInfo=[NSMenuItem sectionHeaderWithTitle:@"Prizma"];
    [_quickMenu addItem:_quickInfo];
    _quickAction=[_quickMenu addItemWithTitle:@"Подключиться" action:@selector(startFromMenu:) keyEquivalent:@""];
    _quickAction.target=self;
    NSMenuItem *show=[_quickMenu addItemWithTitle:@"Показать Prizma" action:@selector(showPrizma:) keyEquivalent:@""];
    show.target=self;
    _quickDevice=[_quickMenu addItemWithTitle:@"Управление устройством" action:@selector(device:) keyEquivalent:@""];
    _quickDevice.target=self;
    _quickDevice.image=[NSImage imageWithSystemSymbolName:@"slider.horizontal.3" accessibilityDescription:nil];
    show.image=[NSImage imageWithSystemSymbolName:@"macwindow" accessibilityDescription:nil];
    [_quickMenu addItem:NSMenuItem.separatorItem];
    _quickAuto=[_quickMenu addItemWithTitle:@"Автовыбор профиля" action:@selector(toggleAutomatic:) keyEquivalent:@""];
    _quickAuto.target=self;
    for (NSInteger i=0;i<RNProfileCount;i++) {
        NSMenuItem *item=[_quickMenu addItemWithTitle:names[i] action:@selector(changeProfile:) keyEquivalent:@""];
        item.tag=i;
        item.target=self;
    }
    [_quickMenu addItem:NSMenuItem.separatorItem];
    [_quickMenu addItemWithTitle:@"Выйти из Prizma" action:@selector(terminate:) keyEquivalent:@"q"].target=NSApp;
}
- (void)updateStatusIcon {
    NSStatusBarButton *button=_statusItem.button;
    if (!button) return;
    NSString *symbol=_transportReady ? @"play.display" : _working ? @"arrow.triangle.2.circlepath" : @"display";
    NSImage *icon=[NSImage imageWithSystemSymbolName:symbol accessibilityDescription:@"Prizma"] ?:
        [NSImage imageWithSystemSymbolName:@"display" accessibilityDescription:@"Prizma"];
    icon.template=YES;
    button.image=icon;
    NSString *state=_transportReady ? @"В сеансе" : _recovering ? @"Восстановление" :
        _working ? @"Подготовка" : @"Быстрое подключение";
    button.toolTip=[NSString stringWithFormat:@"Prizma · %@ · %@",[_profilePicker labelForSegment:_profiles.active],state];
    button.accessibilityLabel=button.toolTip;
}
- (void)showMenuBarIcon:(BOOL)visible {
    if (visible && !_statusItem) {
        _statusItem=[NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
        _statusItem.menu=_quickMenu;
        [self updateStatusIcon];
    } else if (!visible && _statusItem) {
        [NSStatusBar.systemStatusBar removeStatusItem:_statusItem];
        _statusItem=nil;
    }
    _iconMenu.state=visible;
}
- (void)toggleMenuBarIcon:(id)sender {
    BOOL visible=!_iconMenu.state;
    if (!visible && !_window.isVisible) [self showPrizma:nil];
    [self showMenuBarIcon:visible];
    [NSUserDefaults.standardUserDefaults setBool:visible forKey:@"PrizmaMenuBarIcon"];
}
- (void)updateQuickMenu {
    if (!_quickTracking) [self resolveProfile];
    NSString *name=[_profilePicker labelForSegment:_profiles.active];
    NSString *ip=[_profiles stringForKey:@"Host"];
    NSString *alias=[_profiles connectionForHost:ip].name;
    _quickInfo.title=[NSString stringWithFormat:@"%@  ·  %@  ·  %@",alias.length ? alias : @"Prizma",name,ip.length ? ip : @"Нет адреса"];
    BOOL stop=_inSession || _recovering;
    _quickAction.action=stop ? @selector(stopFromMenu:) : @selector(startFromMenu:);
    _quickAction.title=_recovering ? @"Отменить восстановление" : _inSession ? @"Отключиться" :
        _working ? @"Подготовка сеанса…" : ip.length ? @"Подключиться" : @"Указать адрес…";
    _quickAction.image=[NSImage imageWithSystemSymbolName:stop ? @"stop.circle" : @"play.circle" accessibilityDescription:nil];
}
- (void)menuWillOpen:(NSMenu *)menu {
    if (menu!=_quickMenu) return;
    _quickTracking=YES;
    [_screen releaseAll];
}
- (void)menuDidClose:(NSMenu *)menu {
    if (menu==_quickMenu) _quickTracking=NO;
}
- (void)showPrizma:(id)sender {
    if (NSApp.hidden) [NSApp unhide:nil];
    if (_window.miniaturized) [_window deminiaturize:nil];
    [NSApp activate];
    [_window makeKeyAndOrderFront:nil];
    if (_transportReady && !_management && !_capture) [_window makeFirstResponder:_screen];
}
- (void)startFromMenu:(id)sender {
    if (![self canChangeProfile] || !_start.enabled || _sleeping) return;
    // Keep the address shown when this menu was opened. Never retarget
    // the user's click due to a route notification during menu tracking.
    [self showPrizma:nil];
    NSString *host=[_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (![Control valid:host]) {
        [_window makeFirstResponder:_host];
        _status.stringValue=@"Укажите локальный IPv4-адрес RM10";
        return;
    }
    [self quickConnect:sender];
}
- (void)stopFromMenu:(id)sender {
    if ((_inSession || _recovering) && !NSApp.modalWindow) [self disconnect:sender];
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible {
    [self showPrizma:nil];
    return NO;
}
- (BOOL)windowShouldClose:(NSWindow *)window {
    if (_capture) { [self endCapture:NO]; return NO; }
    if (_management) { [self device:nil]; return NO; }
    if (_statusItem && !_working && !_inSession) {
        [window makeFirstResponder:nil];
        [window orderOut:nil];
    } else [NSApp terminate:nil];
    return NO;
}
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    NSMenu *main=[NSMenu new],*menu=[NSMenu new],*edit=[NSMenu new];
    [main addItemWithTitle:@"Prizma" action:nil keyEquivalent:@""].submenu=menu;
    [menu addItemWithTitle:@"О Prizma" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [menu addItem:NSMenuItem.separatorItem];
    NSMenu *session=[[NSMenu alloc] initWithTitle:@"Сеанс"];
    [main addItemWithTitle:session.title action:nil keyEquivalent:@""].submenu=session;
    _sessionMenu=session;
    _deviceMenu=[session addItemWithTitle:@"Управление устройством" action:@selector(device:) keyEquivalent:@"u"];
    _deviceMenu.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagShift;
    _deviceMenu.target=self;
    [session addItemWithTitle:@"Новое подключение…" action:@selector(addConnection:) keyEquivalent:@"n"].target=self;
    [session addItemWithTitle:@"Найти подключение" action:@selector(findConnection:) keyEquivalent:@"f"].target=self;
    [session addItem:NSMenuItem.separatorItem];
    _history=[[RNHistory alloc] initWithFrame:NSMakeRect(0,0,720,550)];
    _history.accessibilityElement=YES;
    _history.accessibilityRole=NSAccessibilityGroupRole;
    [session addItemWithTitle:@"Палитра команд…" action:@selector(commands:) keyEquivalent:@"p"].target=self;
    NSMenuItem *diagnostic=[session addItemWithTitle:@"Диагностика соединения" action:@selector(diagnostics:) keyEquivalent:@"i"];
    diagnostic.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagShift;
    diagnostic.toolTip=@"Графики FPS, пиков задержки, RTT и пропусков";
    diagnostic.target=self;
    [session addItem:NSMenuItem.separatorItem];
    [self buildImageMenu:main];
    NSNotificationCenter *power=NSWorkspace.sharedWorkspace.notificationCenter;
    for (NSString *event in @[NSWorkspaceWillSleepNotification,NSWorkspaceDidWakeNotification])
        [power addObserver:self selector:@selector(powerChange:) name:event object:nil];
    [NSUserDefaults.standardUserDefaults registerDefaults:@{@"PrizmaAutomaticProfile":@YES,@"PrizmaMenuBarIcon":@YES}];
    _profiles=[[RNProfiles alloc] initWithDefaults:NSUserDefaults.standardUserDefaults];
    PZImportAdmin(_profiles,NSUserDefaults.standardUserDefaults,PZSupport());
    _iconMenu=[menu addItemWithTitle:@"Значок в строке меню" action:@selector(toggleMenuBarIcon:) keyEquivalent:@""];
    _iconMenu.target=self;
    [menu addItem:NSMenuItem.separatorItem];
    NSArray *profileNames=@[@"Дома",@"VPN",@"Внешний монитор"];
    [self buildQuickMenu:profileNames];
    _profileMenu=[[NSMenu alloc] initWithTitle:@"Профиль"];
    [session addItemWithTitle:_profileMenu.title action:nil keyEquivalent:@""].submenu=_profileMenu;
    for (NSInteger i=0;i<RNProfileCount;i++) {
        NSMenuItem *item=[_profileMenu addItemWithTitle:profileNames[i] action:@selector(changeProfile:)
            keyEquivalent:@(i+1).stringValue];
        item.keyEquivalentModifierMask=NSEventModifierFlagOption|NSEventModifierFlagCommand;
        item.target=self;
        item.tag=i;
    }
    [_profileMenu addItem:NSMenuItem.separatorItem];
    _autoMenu=[_profileMenu addItemWithTitle:@"Автовыбор профиля" action:@selector(toggleAutomatic:) keyEquivalent:@""];
    _autoMenu.target=self;
    [session addItemWithTitle:@"Подключиться" action:@selector(quickConnect:) keyEquivalent:@"\r"].target=self;
    _stripMenu=[session addItemWithTitle:@"Быстрая панель" action:@selector(toggleStrip:) keyEquivalent:@"j"];
    _stripMenu.target=self;
    _stripMenu.toolTip=@"На полном экране задержите указатель у середины верхнего края";
    _lensMenu=[session addItemWithTitle:@"Лупа 2× под указателем" action:@selector(toggleLens:) keyEquivalent:@"g"];
    _lensMenu.target=self;
    _presetMenu=[[NSMenu alloc] initWithTitle:@"Качество"];
    [session addItemWithTitle:_presetMenu.title action:nil keyEquivalent:@""].submenu=_presetMenu;
    for (NSInteger i=1;i<(NSInteger)PZPresetNames().count;i++) {
        NSMenuItem *item=[_presetMenu addItemWithTitle:PZPresetNames()[i] action:@selector(menuQuality:) keyEquivalent:@""];
        item.tag=PZPresetTags()[i].integerValue;
        item.target=self;
    }
    _menuHUD=[session addItemWithTitle:@"Панель сеанса" action:@selector(panel:) keyEquivalent:@"i"];
    _menuHUD.target=self;
    _menuInput=[session addItemWithTitle:@"Передавать клавиатуру и мышь" action:@selector(input:) keyEquivalent:@"k"];
    _menuInput.target=self;
    for (NSArray *option in @[@[@"Reconnect",@"Восстанавливать соединение"],@[@"AutoQuality",@"Автокачество при нагрузке"],@[@"LocalCursor",@"Локальный курсор"]]) {
        NSMenuItem *item=[session addItemWithTitle:option[1] action:@selector(sessionPreference:) keyEquivalent:@""];
        item.target=self;
        item.representedObject=option[0];
        if ([option[0] isEqual:@"Reconnect"]) _recoveryMenu=item;
        else if ([option[0] isEqual:@"AutoQuality"]) _qualityMenu=item;
        else {
            _cursorMenu=item;
            item.toolTip=@"Подменять распознанную стрелку, текстовый курсор и перекрестие. Остальные формы остаются в видео. Если выключить, виден только указатель HDMI.";
        }
    }
    _fpsMenu=[[NSMenu alloc] initWithTitle:@"Показ на Mac"];
    [session addItemWithTitle:_fpsMenu.title action:nil keyEquivalent:@""].submenu=_fpsMenu;
    for (NSNumber *n in @[@120,@60,@30,@20,@15]) {
        NSMenuItem *item=[_fpsMenu addItemWithTitle:[NSString stringWithFormat:@"%@ FPS",n]
            action:@selector(optionsChanged:) keyEquivalent:[NSString stringWithFormat:@"%ld",(long)_fpsMenu.numberOfItems+1]];
        item.target=self; item.tag=n.integerValue;
    }
    _pacingMenu=[[NSMenu alloc] initWithTitle:@"Показ кадров"];
    [menu addItemWithTitle:_pacingMenu.title action:nil keyEquivalent:@""].submenu=_pacingMenu;
    NSArray *names=@[@"Прогноз Metal · 0.10",@"Резервный буфер · 60/120 FPS",@"Полный экран Metal · 0.7",@"Display Link + VSync · 0.6",@"Display Link · 0.6",@"Адаптивный · 0.5",@"Сразу · 0.4",@"Базовый · 0.3"];
    for (NSInteger i=0;i<(NSInteger)names.count;++i) {
        NSMenuItem *item=[_pacingMenu addItemWithTitle:names[i] action:@selector(selectPacing:) keyEquivalent:@""];
        item.target=self;
        item.tag=RNPredict-i;
        if (item.tag==RNReserve)
            item.toolTip=@"При долгом ожидании кадра Metal временно использует третий буфер. Возвращается к двум, когда задержка проходит.";
    }
    [session addItem:NSMenuItem.separatorItem];
    [session addItemWithTitle:@"Завершить сеанс" action:@selector(disconnect:) keyEquivalent:@"d"].target=self;
    NSMenuItem *fs=[session addItemWithTitle:@"На весь экран" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
    fs.keyEquivalentModifierMask=NSEventModifierFlagControl|NSEventModifierFlagCommand;
    [menu addItem:NSMenuItem.separatorItem];
    [menu addItemWithTitle:@"Выйти из Prizma" action:@selector(terminate:) keyEquivalent:@"q"];
    [main addItemWithTitle:@"Правка" action:nil keyEquivalent:@""].submenu=edit;
    [edit addItemWithTitle:@"Вырезать" action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:@"Копировать" action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:@"Вставить" action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:@"Выделить всё" action:@selector(selectAll:) keyEquivalent:@"a"];
    [self buildInputMenu:main];
    _displayMenu=[[NSMenu alloc] initWithTitle:@"Дисплей"];
    _displayMenu.delegate=self;
    [main addItemWithTitle:_displayMenu.title action:nil keyEquivalent:@""].submenu=_displayMenu;
    [self menuNeedsUpdate:_displayMenu];
    NSMenu *windowMenu=[[NSMenu alloc] initWithTitle:@"Окно"];
    [main addItemWithTitle:windowMenu.title action:nil keyEquivalent:@""].submenu=windowMenu;
    [windowMenu addItemWithTitle:@"Показать Prizma" action:@selector(showPrizma:) keyEquivalent:@""].target=self;
    [windowMenu addItemWithTitle:@"Свернуть" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [windowMenu addItemWithTitle:@"Закрыть окно" action:@selector(performClose:) keyEquivalent:@"w"];
    NSApp.mainMenu=main;
    _window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,960,648)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO];
    _window.title=@"Prizma";
    _window.titlebarAppearsTransparent=YES;
    _window.backgroundColor=NSColor.windowBackgroundColor;
    _window.acceptsMouseMovedEvents=YES;
    _window.contentMinSize=NSMakeSize(780,536);
    _container=_window.contentView;
    _window.displaysWhenScreenProfileChanges=YES;
    _window.delegate=self;
    _window.collectionBehavior=NSWindowCollectionBehaviorFullScreenPrimary;
    _screen=[[Screen alloc] initWithFrame:NSMakeRect(0,0,960,600)];
    __weak App *inputOwner=self;
    _screen.requestTyping=^{ [inputOwner pasteFromMac:nil]; };
    _screen.requestLanguage=^{ [inputOwner changeLanguage:nil]; };
    _screen.requestCopyText=^{ [inputOwner copyVideoText:nil]; };
    _screen.layoutUncertain=^{
        App *owner=inputOwner;
        if (owner) { owner->_languageUnknown=YES; [owner refreshLanguage]; }
    };
    _screen.videoSize=RNSize(@"auto");
    _screen.layer=[CAMetalLayer layer]; _screen.wantsLayer=YES;
    _home=[NSView new]; _bar=[NSView new];
    _sidebar=[[RNConnectionSidebar alloc] initWithFrame:NSMakeRect(0,0,272,648)];
    _sidebar.action=^(RNConnectionAction action,PRConnection *item) { [inputOwner connectionAction:action item:item]; };
    [_sidebar reload:_profiles.connections];
    for (NSView *v in @[_screen,_sidebar,_home,_bar]) [_window.contentView addSubview:v];
    _manage=[NSButton buttonWithTitle:@"Устройство"
        image:[NSImage imageWithSystemSymbolName:@"slider.horizontal.3" accessibilityDescription:nil]
        target:self action:@selector(device:)];
    _manage.toolTip=@"Открыть управление выбранным RM10  ⇧⌘U";
    _sidebar.deviceButton=_manage;
    _home.frame=NSMakeRect(0,0,600,434);
    NSImageView *logo=[NSImageView imageViewWithImage:NSApp.applicationIconImage];
    logo.imageScaling=NSImageScaleProportionallyUpOrDown;
    logo.frame=NSMakeRect(-3,364,68,68);
    [_home addSubview:logo];
    _heading=fieldLabel(_home,@"Prizma",NSMakeRect(74,392,380,32),25,YES);
    _heading.maximumNumberOfLines=1;
    _heading.lineBreakMode=NSLineBreakByTruncatingTail;
    _subtitle=fieldLabel(_home,@"",NSMakeRect(75,371,380,20),13,NO);
    _subtitle.maximumNumberOfLines=1;
    _subtitle.lineBreakMode=NSLineBreakByTruncatingTail;
    _verify=[NSButton buttonWithTitle:@"Проверить" image:[NSImage imageWithSystemSymbolName:@"antenna.radiowaves.left.and.right" accessibilityDescription:nil] target:self action:@selector(verify:)];
    _verify.frame=NSMakeRect(468,377,131,34);
    _verify.toolTip=@"Проверить сопряжение и доступность RM10 без запуска видео";
    [_home addSubview:_verify];
    _automatic=[NSButton checkboxWithTitle:@"Авто" target:self action:@selector(toggleAutomatic:)];
    _automatic.frame=NSMakeRect(6,325,78,28);
    _automatic.accessibilityLabel=@"Автовыбор профиля";
    _automatic.toolTip=@"Приоритет у VPN к RM10, затем у внешнего монитора и домашней сети. Ручной выбор отключает автоматику.";
    _automatic.state=[NSUserDefaults.standardUserDefaults boolForKey:@"PrizmaAutomaticProfile"];
    [_home addSubview:_automatic];
    _profilePicker=[NSSegmentedControl segmentedControlWithLabels:profileNames
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(changeProfile:)];
    _profilePicker.controlSize=NSControlSizeLarge;
    _profilePicker.segmentDistribution=NSSegmentDistributionFillEqually;
    _profilePicker.accessibilityLabel=@"Профиль подключения";
    _profilePicker.accessibilityHelp=@"Настройки каждого профиля сохраняются автоматически.";
    [_profilePicker setToolTip:@"⌥⌘1 · Настройки сохраняются отдельно для каждого профиля." forSegment:RNHome];
    [_profilePicker setToolTip:@"⌥⌘2 · Параметры для VPN. Подключите VPN самостоятельно." forSegment:RNVPN];
    [_profilePicker setToolTip:@"⌥⌘3 · Дисплей можно выбрать внизу окна." forSegment:RNExternal];
    _profilePicker.frame=NSMakeRect(87,322,509,34);
    [_home addSubview:_profilePicker];
    _host=[NSTextField textFieldWithString:@""];
    _host.delegate=self;
    _host.placeholderString=@"IPv4-адрес RM10";
    _host.accessibilityLabel=@"Адрес RM10";
    _host.bezelStyle=NSTextFieldRoundedBezel;
    _host.controlSize=NSControlSizeLarge;
    _host.font=[NSFont monospacedDigitSystemFontOfSize:16 weight:NSFontWeightRegular];
    _host.alignment=NSTextAlignmentCenter;
    _host.cell.usesSingleLineMode=YES;
    _host.frame=NSMakeRect(4,276,251,31);
    _host.target=self; _host.action=@selector(connect:);
    [(NSTextFieldCell *)_host.cell setSendsActionOnEndEditing:NO];
    [_home addSubview:_host];
    _favorite=symbolButton(_home,self,@selector(changeConnection:),@"star",@"В избранное",NSMakeRect(275,272,42,38));
    _editConnection=symbolButton(_home,self,@selector(changeConnection:),@"square.and.pencil",@"Изменить подключение",NSMakeRect(320,272,42,38));
    _favorite.symbolConfiguration=_editConnection.symbolConfiguration=
        [NSImageSymbolConfiguration configurationWithPointSize:18 weight:NSFontWeightMedium];
    _saveConnection=[NSButton buttonWithTitle:@"Сохранить…" target:self action:@selector(addConnection:)];
    _saveConnection.frame=NSMakeRect(263,274,108,34);
    [_home addSubview:_saveConnection];
    _start=[NSButton buttonWithTitle:@"Подключиться" target:self action:@selector(connect:)];
    _start.controlSize=NSControlSizeLarge;
    _start.bezelColor=NSColor.controlAccentColor;
    _start.keyEquivalent=@"\r";
    _start.frame=NSMakeRect(378,271,222,44);
    [_home addSubview:_start];
    NSBox *group=[NSBox new];
    group.boxType=NSBoxCustom;
    group.titlePosition=NSNoTitle;
    group.borderWidth=1;
    group.cornerRadius=14;
    group.fillColor=NSColor.controlBackgroundColor;
    group.borderColor=NSColor.separatorColor;
    group.contentViewMargins=NSZeroSize;
    group.frame=NSMakeRect(4,116,592,143);
    [_home addSubview:group];
    NSView *body=group.contentView;
    _preset=[self popup:body label:@"Качество" y:94 symbol:@"slider.horizontal.3" titles:PZPresetNames() tags:PZPresetTags()];
    [_preset itemAtIndex:0].enabled=NO;
    _preset.autoenablesItems=NO;
    _preset.toolTip=@"Запрос HEVC до 150 Мбит/с. Фактическая скорость зависит от прошивки, изображения и сети.";
    _fps=[self popup:body label:@"Показ на Mac" y:55 symbol:@"speedometer" titles:@[@"120 FPS",@"60 FPS",@"30 FPS",@"20 FPS",@"15 FPS"] tags:@[@120,@60,@30,@20,@15]];
    _fps.toolTip=@"Лимит показа на Mac. На Prizma OS 120 FPS запрашивает 1080p120 при профиле HDMI fhd120.";
    _bitrate=[self popup:body label:@"Битрейт H.265" y:16 symbol:@"waveform.path.ecg" titles:@[@"150 Мбит/с",@"120 Мбит/с",@"100 Мбит/с",@"80 Мбит/с",@"60 Мбит/с",@"50 Мбит/с",@"40 Мбит/с",@"30 Мбит/с",@"25 Мбит/с",@"20 Мбит/с",@"10 Мбит/с"] tags:@[@150,@120,@100,@80,@60,@50,@40,@30,@25,@20,@10]];
    _bitrate.toolTip=@"Запрос к серверу при подключении. Фактический поток зависит от изображения и ограничений RM10.";
    for (int i=0;i<2;i++) {
        NSBox *rule=[NSBox new]; rule.boxType=NSBoxSeparator;
        rule.frame=NSMakeRect(18,51+39*i,554,1);
        [body addSubview:rule];
    }
    _hint=fieldLabel(_home,@"",NSMakeRect(7,74,587,36),13,NO);
    _viewOnly=[NSButton checkboxWithTitle:@"Только просмотр" target:self action:@selector(input:)];
    _fullscreen=[NSButton checkboxWithTitle:@"На весь экран" target:self action:@selector(optionsChanged:)];
    _viewOnly.frame=NSMakeRect(6,44,154,27);
    _fullscreen.frame=NSMakeRect(467,44,130,27);
    _displayButton=[NSButton buttonWithTitle:@"Текущий дисплей"
        image:[NSImage imageWithSystemSymbolName:@"display" accessibilityDescription:nil]
        target:self action:@selector(showDisplayMenu:)];
    _displayButton.frame=NSMakeRect(196,40,224,33);
    _displayButton.accessibilityLabel=@"Дисплей для сеанса";
    _displayButton.cell.lineBreakMode=NSLineBreakByTruncatingTail;
    for (NSButton *b in @[_viewOnly,_displayButton,_fullscreen]) [_home addSubview:b];
    _status=label(RNSessionTip,13,NSFontWeightRegular,NSColor.secondaryLabelColor);
    _status.frame=NSMakeRect(0,0,600,38);
    [_home addSubview:_status];
    _bar.frame=NSMakeRect(0,0,780,48);
    _bar.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    symbolButton(_bar,self,@selector(toggleStrip:),@"rectangle.topthird.inset.filled",@"Быстрая панель  ⌘J",NSMakeRect(40,10,28,28));
    symbolButton(_bar,self,@selector(panel:),@"chart.bar.fill",@"Панель сеанса  ⌘I",NSMakeRect(8,10,28,28));
    _stats=label(@"",13,NSFontWeightMedium,NSColor.secondaryLabelColor);
    _stats.font=[NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightMedium];
    _stats.maximumNumberOfLines=1;
    _stats.lineBreakMode=NSLineBreakByTruncatingTail;
    _stats.alignment=NSTextAlignmentLeft;
    _stats.frame=NSMakeRect(43,12,250,22);
    _copyButton=symbolButton(_bar,self,@selector(copyVideoText:),@"text.viewfinder",@"Скопировать текст с видео  ⇧⌘C",NSZeroRect);
    _pasteButton=symbolButton(_bar,self,@selector(pasteFromMac:),@"doc.on.clipboard",@"Ввести текст с Mac  ⇧⌘V",NSZeroRect);
    _languageButton=[NSButton buttonWithTitle:@"EN" image:[NSImage imageWithSystemSymbolName:@"globe" accessibilityDescription:nil]
        target:self action:@selector(changeLanguage:)];
    _languageButton.font=[NSFont systemFontOfSize:12 weight:NSFontWeightSemibold];
    [_bar addSubview:_languageButton];
    _manageSession=symbolButton(_bar,self,@selector(device:),@"slider.horizontal.3",@"Управление устройством  ⇧⌘U",NSMakeRect(296,10,28,28));
    [_bar addSubview:_stats];
    _liveFPS=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(462,7,102,32) pullsDown:NO];
    _liveFPS.accessibilityLabel=@"Лимит FPS на Mac";
    for (NSMenuItem *item in _fps.itemArray) {
        [_liveFPS addItemWithTitle:item.title]; _liveFPS.lastItem.tag=item.tag;
    }
    _liveFPS.target=self; _liveFPS.action=@selector(optionsChanged:);
    _input=[NSButton checkboxWithTitle:@"Ввод" target:self action:@selector(input:)];
    NSButton *stop=[NSButton buttonWithTitle:@"Отключиться" target:self action:@selector(disconnect:)];
    _input.frame=NSMakeRect(576,11,63,26);
    stop.frame=NSMakeRect(641,7,133,34);
    for (NSView *b in @[_liveFPS,_input,stop]) { b.autoresizingMask=NSViewMinXMargin; [_bar addSubview:b]; }
    [self buildPanel];
    [self installStrip];
    [self loadProfile];
    [self observeProfileChanges];
    [self resolveProfile];
    [self showMenuBarIcon:[NSUserDefaults.standardUserDefaults boolForKey:@"PrizmaMenuBarIcon"]];
    [self layout];
    [_window center];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(refresh:) userInfo:nil repeats:YES];
    if (_statusItem && [NSProcessInfo.processInfo.arguments containsObject:@"--menu-bar"]) return;
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_host.stringValue.length?_start:_host];
    [NSApp activate];
}
@end
static void importLegacySettings(void) {
    NSUserDefaults *d=NSUserDefaults.standardUserDefaults;
    if ([d boolForKey:@"ImportedLegacySettings"]) return;
    NSDictionary *old=[d persistentDomainForName:@"local.rackside.Native"];
    for (NSString *key in @[@"Host",@"PairedProfiles",@"ChromaMode",@"BaseOnly",@"HDMIMode",
                            @"DisplayFPS",@"VideoMbps",@"EnterFullscreen",@"ViewOnly"]) {
        if (![d objectForKey:key] && old[key]) [d setObject:old[key] forKey:key];
    }
    [d setBool:YES forKey:@"ImportedLegacySettings"];
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        struct rlimit noCore={0,0};
        if (setrlimit(RLIMIT_CORE,&noCore)) return 19;
        umask(0077);
        [NSApplication sharedApplication];
        if (argc==2 && !strcmp(argv[1],"--rm10-measure")) return measure(NO);
        if (argc==2 && !strcmp(argv[1],"--rm10-pipe")) return measure(YES);
        if ([NSBundle.mainBundle.bundleIdentifier isEqual:@"local.mindw0rk.Prizma.unified"]) {
            NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
            PZImportClient(defaults,[defaults persistentDomainForName:@"local.mindw0rk.Prizma"]);
            importLegacySettings();
        }
        if (argc==2 && !strcmp(argv[1],"--check")) {
            RNProfiles *profiles=[[RNProfiles alloc] initWithDefaults:NSUserDefaults.standardUserDefaults];
            Control *c=PZControl([profiles stringForKey:@"Host"],NSUserDefaults.standardUserDefaults);
            if (!c.paired) return 3;
            [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
            [NSApp finishLaunching];
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
              @autoreleasepool {
                if (![c check]) { fprintf(stderr,"%s\n",(c.problem ?: @"No HDMI app").UTF8String); exit(4); }
                puts("TLS pin, local identity and RM10 HDMI OK");
                exit(0);
              }
            });
            [NSApp run];
            return 4;
        }
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        App * __attribute__((objc_precise_lifetime)) app=[App new];
        NSApp.delegate=app;
        [NSApp run];
        return 0;
    }
}
