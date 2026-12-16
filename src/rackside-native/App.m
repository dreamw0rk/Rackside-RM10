// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"
#import "HDMI.h"
#import "Surface.h"
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
static NSString *const RNSessionTip=@"В сеансе   ⌘I  Панель    ·    ⌘K  Ввод    ·    ⌘D  Отключиться";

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
    Video *video=[[Video alloc] initWithLayer:layer];
    if (!video) return 25;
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

@interface App : NSObject <NSApplicationDelegate,NSWindowDelegate,NSTextFieldDelegate>
@end
@implementation App {
    NSWindow *_window;
    Screen *_screen;
    NSView *_home, *_bar, *_container;
    NSColor *_savedBackground;
    BOOL _fullReady,_changingRoot;
    NSTextField *_host,*_status,*_stats;
    NSButton *_verify,*_start,*_adaptive,*_input,*_viewOnly,*_fullscreen;
    NSPopUpButton *_preset,*_resolution,*_fps,*_bitrate,*_liveFPS;
    NSTextField *_hint;
    NSMenu *_fpsMenu;
    Video *_video;
    BOOL _enteredForSession, _transportReady, _showHUD;
    NSVisualEffectView *_hud;
    NSTextField *_hudSource, *_hudFPS, *_hudRate, *_hudRTT, *_hudTime, *_hudColor;
    NSPopUpButton *_hudLimit;
    NSButton *_hudInput;
    NSPopUpButton *_detail, *_hudAdaptive, *_hudRateLimit;
    RNChroma _preferredLayer;
    unsigned _requestMbps;
    NSMenuItem *_menuInput, *_menuHUD;
    NSMenuItem *_menuMode;
    NSMenu *_pacingMenu;
    RNDisplayPolicy _mode;
    BOOL _inSession,_working,_quitting,_rgbSession,_reconnect,_rgbApproved;
    NSInteger _previousResolution;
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
- (NSPopUpButton *)popup:(NSView *)parent label:(NSString *)name y:(int)y titles:(NSArray *)titles tags:(NSArray *)tags {
    NSArray *symbols=@[@"slider.horizontal.3",@"display",@"speedometer",@"waveform.path.ecg",@"paintpalette"];
    NSImageView *glyph=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:symbols[(208-y)/48] accessibilityDescription:nil]];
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
- (void)buildPanel {
    _hud=[[NSVisualEffectView alloc] initWithFrame:NSMakeRect(0,0,620,192)];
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
    _hudColor.toolTip=@"Доля кадров, для которых применён дополнительный цветовой слой";
    symbolButton(_hud,self,@selector(panel:),@"xmark.circle.fill",@"Скрыть панель  ⌘I",NSMakeRect(577,110,29,27));
    _hudFPS=[self metric:@"Показ на Mac" x:22 help:@"Показанные кадры в секунду. Если меток показа нет, выводится частота завершения GPU."];
    _hudRate=[self metric:@"Поток H.265" x:166 help:@"Полученные видеоданные за последнюю секунду без сетевых заголовков"];
    _hudRTT=[self metric:@"Сеть · RTT" x:332 help:@"Оценка времени туда и обратно по каналу управления Moonlight"];
    _hudTime=[self metric:@"До показа" x:470 help:@"Среднее от поступления собранного кадра на Mac до показа Metal. Без захвата HDMI и сети."];
    _hudLimit=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(17,10,111,32) pullsDown:NO];
    _hudLimit.accessibilityLabel=_liveFPS.accessibilityLabel;
    for (NSMenuItem *item in _fps.itemArray) {
        [_hudLimit addItemWithTitle:item.title];
        _hudLimit.lastItem.tag=item.tag;
    }
    _hudLimit.target=self; _hudLimit.action=@selector(optionsChanged:);
    _hudAdaptive=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(135,10,180,32) pullsDown:NO];
    _hudAdaptive.autoenablesItems=NO;
    for (NSMenuItem *option in _detail.itemArray) {
        [_hudAdaptive addItemWithTitle:option.tag ? option.title : @"Цвет · авто"];
        _hudAdaptive.lastItem.tag=option.tag;
    }
    _hudAdaptive.accessibilityLabel=@"Режим цвета";
    _hudAdaptive.target=self; _hudAdaptive.action=@selector(optionsChanged:);
    _hudAdaptive.toolTip=_detail.toolTip;
    _hudInput=[NSButton checkboxWithTitle:@"Ввод" target:self action:@selector(input:)];
    _hudInput.frame=NSMakeRect(331,13,69,26);
    _hudInput.toolTip=@"Передавать клавиши и мышь  ⌘K";
    NSButton *leave=[NSButton buttonWithTitle:@"Отключиться" target:self action:@selector(disconnect:)];
    leave.frame=NSMakeRect(473,8,135,34);
    leave.toolTip=@"Завершить сеанс  ⌘D";
    symbolButton(_hud,self,@selector(fullscreen:),@"arrow.up.left.and.arrow.down.right",@"На весь экран или обратно  ⌃⌘F",NSMakeRect(413,11,33,30));
    for (NSControl *item in @[_hudLimit,_hudAdaptive,_hudInput,leave]) [_hud addSubview:item];
    for (NSView *sub in _hud.subviews) [sub setFrameOrigin:NSMakePoint(sub.frame.origin.x,sub.frame.origin.y+42)];
    fieldLabel(_hud,@"Битрейт при следующем подключении",NSMakeRect(22,13,317,22),13,NO);
    _hudRateLimit=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(333,9,145,32) pullsDown:NO];
    _hudRateLimit.accessibilityLabel=@"Битрейт следующего сеанса";
    _hudRateLimit.target=self; _hudRateLimit.action=@selector(optionsChanged:);
    for (NSMenuItem *item in _bitrate.itemArray) {
        [_hudRateLimit addItemWithTitle:item.title]; _hudRateLimit.lastItem.tag=item.tag;
    }
    [_hud addSubview:_hudRateLimit];
}
- (void)fullscreen:(id)sender { [_window toggleFullScreen:nil]; }
- (void)panel:(id)sender {
    if (!_transportReady) return;
    [_screen releaseAll];
    _showHUD=!_showHUD;
    _menuHUD.state=_showHUD;
    [self layout];
    [_window makeFirstResponder:_screen];
}
- (void)layout {
    if (_changingRoot) return;
    BOOL full=(_window.styleMask & NSWindowStyleMaskFullScreen)!=0 && _inSession;
    CGSize size=_screen.videoSize;
    if (!size.width) return;
    BOOL solo=full && _fullReady && _mode==RNSurface && !_showHUD;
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
        if (_inSession) [_window makeFirstResponder:_screen];
        _changingRoot=NO;
    }
    NSSize s=_window.contentView.bounds.size;
    _bar.hidden=!_inSession || full;
    _hud.hidden=!_inSession || !_showHUD;
    [_hud setFrameOrigin:NSMakePoint(round((s.width-620)/2),s.height-224)];
    _home.hidden=_inSession;
    if (!solo) _window.backgroundColor=_inSession ? NSColor.blackColor : NSColor.windowBackgroundColor;
    _screen.hidden=!_inSession;
    if (!solo) {
        _home.frame=NSMakeRect(round((s.width-600)/2),round((s.height-512)/2),600,512);
        _bar.frame=NSMakeRect(0,0,s.width,48);
        CGFloat footer=full ? 0 : 48;
        NSRect fit=RNFitRect(NSMakeRect(0,footer,s.width,s.height-footer),size);
        _screen.frame=NSMakeRect(round(fit.origin.x),round(fit.origin.y),round(fit.size.width),round(fit.size.height));
    }
    ((CAMetalLayer *)_screen.layer).drawableSize=size;
}
- (void)windowDidResize:(NSNotification *)n { [self layout]; }
- (void)windowDidEnterFullScreen:(NSNotification *)n { _fullReady=YES; [self layout]; }
- (void)windowWillExitFullScreen:(NSNotification *)n { _fullReady=NO; [self layout]; }
- (void)windowDidFailToExitFullScreen:(NSWindow *)w { _fullReady=YES; [self layout]; }
- (void)windowDidExitFullScreen:(NSNotification *)n { _fullReady=NO; [self layout]; }
- (void)windowDidResignKey:(NSNotification *)n { [_screen releaseAll]; }
- (void)applicationDidResignActive:(NSNotification *)n { [_screen releaseAll]; }
- (NSString *)resolution {
    NSInteger selected=_resolution.indexOfSelectedItem;
    return selected>0 && selected<=4 ? RNResolutions()[selected-1] : @"auto";
}
- (BOOL)canChoose:(RNChroma)mode size:(CGSize)size {
    return mode==RNChromaAuto || mode==RNBase || RNChromaForSize(size,mode)==mode;
}
- (void)updateMode {
    RNChroma choice=RNChromaPref(_detail.selectedTag);
    // Temporary RGB never writes a persistent 1080p EDID. Restore the
    // saved display selection when leaving this mode on the home page.
    BOOL temporary=RNRGB(choice);
    if (temporary && _resolution.numberOfItems==5) {
        _previousResolution=_resolution.indexOfSelectedItem;
        [_resolution addItemWithTitle:@"1920 × 1080 · на сеанс"];
        [_resolution selectItemAtIndex:5];
    } else if (!temporary && _resolution.numberOfItems==6) {
        [_resolution removeItemAtIndex:5];
        [_resolution selectItemAtIndex:choice==RNAdaptive422 ? 0 : _previousResolution];
    }
    if (temporary) [_resolution itemAtIndex:5].title=choice==RNWide444 ?
        @"2304 × 1440 · на сеанс" : @"1920 × 1080 · на сеанс";
    _resolution.enabled=!_working && !temporary;
    BOOL automatic=[self.resolution isEqual:@"auto"];
    CGSize selected=RNSize(self.resolution);
    for (NSMenuItem *item in _detail.itemArray)
        item.enabled=automatic || RNRGB(item.tag) || [self canChoose:item.tag size:selected];
    for (NSMenuItem *item in _hudAdaptive.itemArray)
        item.enabled=[self canChoose:item.tag size:_screen.videoSize] ||
            (RNRGB(item.tag) && (RNCanColor(_screen.videoSize) || _rgbSession)) ||
            (item.tag==RNAdaptive422 && _rgbSession);
    [_hudAdaptive selectItemWithTag:[self canChoose:choice size:_screen.videoSize] ? choice : RNBase];
    RNChroma available=RNChromaForSize(_inSession ? _screen.videoSize : selected,RNChromaAuto);
    BOOL supported=available!=RNBase || (!_inSession && automatic);
    BOOL applying=choice!=RNBase && (choice==RNChromaAuto || (_inSession && [self canChoose:choice size:_screen.videoSize]) || choice==available || (!_inSession && automatic));
    _adaptive.state=_menuMode.state=supported && applying;
    _detail.enabled=!_working;
    _adaptive.enabled=_hudAdaptive.enabled=supported;
    _menuMode.enabled=supported;
    if (!_inSession) {
        if (choice==RNWide444)
            _hint.stringValue=@"Экспериментальный RGB888 при 2304 × 1440. Нужна служба RGB Wide на RM10.";
        else if (choice==RNAdaptive444)
            _hint.stringValue=@"RGB888 на один сеанс. После отключения RM10 вернёт 2304 × 1440 и DVBM.";
        else if (choice==RNAdaptive422)
            _hint.stringValue=@"4:2:2 работает при 2304 × 1440 с DVBM и включённым дополнительным слоем.";
        else if (automatic)
            _hint.stringValue=@"Авто оставляет текущий сигнал HDMI. Лимит FPS действует только на Mac.";
        else if (available==RNAdaptive422 && choice!=RNBase)
            _hint.stringValue=@"Смена HDMI через SSH. В этом режиме DVBM поддерживает Adaptive 4:2:2.";
        else
            _hint.stringValue=@"Смена HDMI через SSH. Со штатным сервером в этом режиме доступен цвет 4:2:0.";
    }
}
- (void)updateOptions {
    unsigned fps=RNDisplayFPS(_fps.selectedTag), mbps=RNMbps(_bitrate.selectedTag);
    NSInteger preset=fps==60 && mbps==60 ? 1 : fps==60 && mbps==30 ? 2 : fps==30 && mbps==10 ? 3 : 0;
    [_preset selectItemWithTag:preset];
    [_liveFPS selectItemWithTag:fps];
    [_hudLimit selectItemWithTag:fps];
    for (NSMenuItem *item in _fpsMenu.itemArray) item.state=item.tag==fps ? NSControlStateValueOn : NSControlStateValueOff;
    [_hudRateLimit selectItemWithTag:mbps];
    [self updateMode];
}
- (BOOL)confirmSwitch:(RNChroma)target {
    BOOL rgb=RNRGB(target);
    NSAlert *a=[NSAlert new];
    a.messageText=rgb ? @"Включить RGB888 и Adaptive 4:4:4?" : @"Вернуться к DVBM и Adaptive 4:2:2?";
    a.informativeText=target==RNWide444 ?
        @"Включится экспериментальный RGB888 при 2304 × 1440. Нужны служба RGB Wide, SSH и свободный выход HDMI. При смене режима экран погаснет, может потребоваться повторный вход в VDI. При отключении RM10 вернёт DVBM." : rgb ?
        @"Для одного сеанса RM10 переключит HDMI на 1920 × 1080. Нужны RC2.5, SSH, профиль DVBM 2304 × 1440 с Adaptive 4:2:2 и свободный выход HDMI. При отключении исходный режим вернётся. Экран погаснет примерно на полминуты. Может потребоваться повторный вход в VDI." :
        @"Приложение завершит RGB-сеанс, дождётся сигнала 2304 × 1440 и подключится заново. Экран ненадолго погаснет. Может потребоваться повторный вход в VDI.";
    [a addButtonWithTitle:@"Отмена"];
    [a addButtonWithTitle:@"Переключить"];
    return [a runModal]==NSAlertSecondButtonReturn;
}
- (void)optionsChanged:(id)sender {
    if (sender==_preset) {
        NSInteger p=_preset.selectedTag;
        if (p>0) {
            [_fps selectItemWithTag:p==3?30:60];
            [_bitrate selectItemWithTag:p==1?60:p==2?30:10];
        }
    }
    if (sender==_liveFPS || sender==_hudLimit) [_fps selectItemWithTag:[sender selectedTag]];
    if ([sender isKindOfClass:NSMenuItem.class]) [_fps selectItemWithTag:[sender tag]];
    if (sender==_hudRateLimit) [_bitrate selectItemWithTag:_hudRateLimit.selectedTag];
    if (sender==_hudAdaptive) {
        RNChroma target=RNChromaPref(_hudAdaptive.selectedTag);
        BOOL rgb=RNRGB(target);
        if (!_transportReady || _reconnect) { [self updateMode]; return; }
        if ((rgb && (!_rgbSession || (target==RNWide444)!=RNCanColor(_screen.videoSize))) || (target==RNAdaptive422 && _rgbSession)) {
            // The modal loop can process a remote disconnect.
            Video *current=_video;
            if (![self confirmSwitch:target] || !_transportReady || _video!=current || _quitting) {
                [self updateMode];
                return;
            }
            _reconnect=YES;
            _rgbApproved=rgb;
            _previousResolution=0;
            [_resolution selectItemAtIndex:0];
            [_detail selectItemWithTag:target];
            [self disconnect:nil];
            return;
        }
        [_detail selectItemWithTag:target];
    }
    if (sender==_resolution && ![self.resolution isEqual:@"auto"] &&
        ![self canChoose:_detail.selectedTag size:RNSize(self.resolution)])
        [_detail selectItemWithTag:RNChromaAuto];
    RNChroma choice=RNChromaPref(_detail.selectedTag);
    if (choice!=RNBase) _preferredLayer=choice;
    [_video setChroma:choice];
    setAdaptive(choice!=RNBase);
    [_video setDisplayFPS:RNDisplayFPS(_fps.selectedTag)];
    NSUserDefaults *d=NSUserDefaults.standardUserDefaults;
    [d setInteger:choice forKey:@"ChromaMode"];
    [d setBool:choice==RNBase forKey:@"BaseOnly"];
    [self updateMode];
    if (!RNRGB(choice)) [d setObject:self.resolution forKey:@"HDMIMode"];
    [d setInteger:RNDisplayFPS(_fps.selectedTag) forKey:@"DisplayFPS"];
    [d setInteger:RNMbps(_bitrate.selectedTag) forKey:@"VideoMbps"];
    [d setBool:_fullscreen.state==NSControlStateValueOn forKey:@"EnterFullscreen"];
    if (!_inSession) _status.stringValue=RNSessionTip;
    [self updateOptions];
    if (_inSession) [_window makeFirstResponder:_screen];
}
- (void)editingEnabled:(BOOL)enabled {
    for (NSControl *control in @[_host,_verify,_start,_preset,_resolution,_bitrate,_fps,_detail,_viewOnly,_fullscreen])
        control.enabled=enabled;
    [self updateMode];
}
- (void)selectPacing:(NSMenuItem *)item {
    if (_working || item.menu!=_pacingMenu) return;
    _mode=item.tag;
    for (NSMenuItem *choice in _pacingMenu.itemArray)
        choice.state=choice==item ? NSControlStateValueOn : NSControlStateValueOff;
}
- (BOOL)validateMenuItem:(NSMenuItem *)item {
    if (item==_menuHUD || item==_menuInput) return _transportReady;
    if (item==_menuMode) return _adaptive.enabled && (!_working || _transportReady);
    if (item.menu==_fpsMenu) return !_working || _inSession;
    if (item.action==@selector(disconnect:)) return _inSession;
    return item.menu!=_pacingMenu || !_working;
}
- (void)toggle:(id)sender {
    RNChroma layer=_preferredLayer;
    if ((_inSession && ![self canChoose:layer size:_screen.videoSize]) ||
        (!_inSession && ![self.resolution isEqual:@"auto"] && ![self canChoose:layer size:RNSize(self.resolution)]))
        layer=RNChromaAuto;
    [_detail selectItemWithTag:_menuMode.state ? RNBase : layer];
    [self optionsChanged:_detail];
}
- (void)input:(id)sender {
    if (sender==_menuInput) _input.state=!_input.state;
    if (sender==_hudInput) _input.state=_hudInput.state;
    if (sender==_viewOnly) _input.state=_viewOnly.state==NSControlStateValueOn ? NSControlStateValueOff : NSControlStateValueOn;
    _viewOnly.state=_input.state==NSControlStateValueOn ? NSControlStateValueOff : NSControlStateValueOn;
    [NSUserDefaults.standardUserDefaults setBool:_viewOnly.state==NSControlStateValueOn forKey:@"ViewOnly"];
    _menuInput.state=_hudInput.state=_input.state;
    _screen.forwarding=_transportReady && _input.state==NSControlStateValueOn;
    if (_inSession) [_window makeFirstResponder:_screen];
}
- (void)refresh:(id)sender {
    if (!_transportReady) return;
    unsigned frames=atomic_exchange(&presented,0),enh=atomic_exchange(&applied,0);
    unsigned gpu=atomic_exchange(&completed,0),color=atomic_exchange(&colored,0);
    BOOL shown=frames!=0;
    if (!shown) { frames=gpu; enh=color; }
    double t=nowUS()/1e6,dt=MAX(.001,t-_last);
    double rate=[_video takeBytes]*8.0/1e6/dt;
    NSString *format=RNSizeTitle(_screen.videoSize);
    RNChroma layer=RNChromaForSize(_screen.videoSize,RNChromaPref(_detail.selectedTag));
    NSString *chroma=layer!=RNBase && frames && enh ?
        [NSString stringWithFormat:@"%@ · %.0f%%",(RNRGB(layer) || _rgbSession) ? @"4:4:4" : @"4:2:2",100.*MIN(enh,frames)/frames] :
        (frames ? @"4:2:0" : @"—");
    _stats.stringValue=frames ? [NSString stringWithFormat:@"%@   %.1f %@   %.1f Мбит/с",
        format,frames/dt,shown?@"FPS":@"GPU/с",rate] : @"HEVC   Ожидание кадра…";
    _stats.toolTip=[NSString stringWithFormat:@"H.265 · %@ · %@ · Запрошено %ld Мбит/с",format,chroma,(long)_requestMbps];
    _adaptive.title=_adaptive.enabled && !_adaptive.state ? @"Адаптивный" : chroma;
    _hudSource.stringValue=[NSString stringWithFormat:@"RM10 HDMI   ·   %@",format];
    _hudColor.stringValue=[NSString stringWithFormat:@"%u Мбит/с  ·  %@",_requestMbps,chroma];
    _hudFPS.stringValue=frames ? [NSString stringWithFormat:@"%.1f %@",frames/dt,shown?@"FPS":@"GPU/с"] : @"—";
    _hudRate.stringValue=[NSString stringWithFormat:@"%.1f Мбит/с",rate];
    double delay=[_video takePresentationMS];
    _hudTime.stringValue=delay>0 ? [NSString stringWithFormat:@"%.1f мс",delay] : @"—";
    uint32_t rtt=0,variance=0;
    // Both session callbacks run synchronously on this queue. Never
    // query ENet after the worker starts tearing down its mutex.
    _hudRTT.stringValue=LiGetEstimatedRttInfo(&rtt,&variance) ? [NSString stringWithFormat:@"%u мс",rtt] : @"—";
    _last=t;
}
- (void)disconnect:(id)sender {
    _transportReady=NO;
    _screen.forwarding=NO;
    atomic_store(&stopping,true);
}
- (void)finish:(NSString *)text {
    _inSession=_working=_transportReady=_showHUD=NO;
    _menuHUD.state=NSControlStateValueOff;
    _window.title=@"Prizma";
    _screen.forwarding=NO;
    _video=nil;
    [self editingEnabled:YES];
    BOOL again=_reconnect && !_quitting;
    _reconnect=_rgbSession=NO;
    if (again) {
        [self optionsChanged:_detail];
        [self connect:nil];
        return;
    }
    _rgbApproved=NO;
    if (_enteredForSession && (_window.styleMask & NSWindowStyleMaskFullScreen)) [_window toggleFullScreen:nil];
    _enteredForSession=NO;
    _start.title=@"Подключиться";
    _status.stringValue=text;
    [self layout];
    [_window makeFirstResponder:_start];
    if (_quitting) [NSApp replyToApplicationShouldTerminate:YES];
}
- (void)controlTextDidChange:(NSNotification *)note {
    if (note.object==_host) _status.stringValue=@"";
}
- (void)verify:(id)sender {
    if (_working) return;
    NSString *ip=[_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    Control *control=[[Control alloc] initWithHost:ip];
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
- (void)connect:(id)sender {
    if (_working) return;
    BOOL approved=_rgbApproved;
    _rgbApproved=NO;
    NSString *ip=[_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    Control *c=[[Control alloc] initWithHost:ip];
    if (!c) { _status.stringValue=@"Укажите локальный IPv4-адрес RM10"; return; }
    NSString *pin=nil;
    if (!c.paired) {
        char *digits=LiGeneratePairingPin();
        if (!digits) return;
        pin=@(digits);
        LiFreePairingPin(digits);
        NSAlert *a=[NSAlert new];
        a.messageText=[NSString stringWithFormat:@"Сопряжение с %@  ·  %@",ip,pin];
        a.informativeText=@"Введите этот PIN на RM10 в настройках Moonlight. Затем нажмите «Продолжить».";
        [a addButtonWithTitle:@"Продолжить"];
        [a addButtonWithTitle:@"Отмена"];
        if ([a runModal]!=NSAlertFirstButtonReturn) return;
    }
    [NSUserDefaults.standardUserDefaults setObject:ip forKey:@"Host"];
    NSString *mode=self.resolution;
    unsigned mbps=RNMbps(_bitrate.selectedTag);
    _requestMbps=mbps;
    RNChroma choice=RNChromaPref(_detail.selectedTag);
    BOOL rgb=RNRGB(choice);
    if (rgb && !approved && ![self confirmSwitch:choice]) return;
    if (rgb) mode=choice==RNWide444 ? @"2304x1440" : @"1920x1080";
    BOOL color=RNChromaForSize(RNSize(mode),choice)==RNAdaptive422;
    _screen.videoSize=RNSize(mode);
    _adaptive.title=@"Адаптивный";
    _screen.wantsLayer=NO;
    _screen.layer=[CAMetalLayer layer];
    _screen.wantsLayer=YES;
    [self layout];
    Video *v=[[Video alloc] initWithLayer:(CAMetalLayer *)_screen.layer
        policy:_mode];
    if (!v) { [self finish:@"Не удалось запустить Metal"]; return; }
    _video=v;
    [v setChroma:choice];
    [v setDisplayFPS:RNDisplayFPS(_fps.selectedTag)];
    __weak Video *active=v;
    v.sizeChanged=^(CGSize size){
        if (!active || self->_video!=active) return;
        self->_screen.videoSize=size;
        [self updateMode];
        [self layout];
    };
    _working=YES;
    [self editingEnabled:NO];
    _start.title=@"Подключение…";
    _status.stringValue=rgb ? @"Переключаю HDMI на RGB888 · до 90 секунд…" : @"Проверяю RM10 HDMI";
    atomic_store(&stopping,false);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            BOOL ready=c.paired || [c pair:pin];
            RNBoard *board=nil;
            BOOL startedRGB=NO;
            if (ready && rgb && !atomic_load(&stopping)) {
                board=[[RNBoard alloc] initWithHost:ip];
                ready=[c check] && !c.occupied && [board beginRGBWide:choice==RNWide444];
                startedRGB=ready;
            } else if (ready && ![mode isEqual:@"auto"] && !atomic_load(&stopping)) {
                board=[[RNBoard alloc] initWithHost:ip];
                ready=[c check] && [board prepare:mode color:color confirm:^BOOL(NSString *from,NSString *to,BOOL useColor) {
                    __block BOOL ok=NO;
                    dispatch_sync(dispatch_get_main_queue(),^{
                        if (atomic_load(&stopping)) return;
                        NSAlert *alert=[NSAlert new];
                        alert.messageText=[NSString stringWithFormat:@"Сменить HDMI с %@ на %@?",RNSizeTitle(RNSize(from)),RNSizeTitle(RNSize(to))];
                        alert.informativeText=[NSString stringWithFormat:
                            @"RM10 (%@) сохранит новый режим для всех клиентов. Экран ненадолго погаснет. Возможно, понадобится переподключить VDI. %@",ip,
                            useColor ? @"Будет запрошен Adaptive 4:2:2." : @"Дополнительный слой 4:2:2 будет выключен на RM10."];
                        [alert addButtonWithTitle:@"Отмена"];
                        [alert addButtonWithTitle:@"Сменить и подключиться"];
                        ok=[alert runModal]==NSAlertSecondButtonReturn;
                        if (ok) self->_status.stringValue=@"Переключаю HDMI и проверяю сигнал…";
                    });
                    return ok;
                }];
            }
            NSDictionary *cfg=ready && !atomic_load(&stopping) ? [c launchMode:mode mbps:mbps] : nil;
            int rc=cfg ? play(v,cfg,^{
                if (atomic_load(&stopping)) return;
                self->_rgbSession=startedRGB;
                self->_inSession=self->_transportReady=YES;
                self->_window.title=@"Prizma   ·   RM10 HDMI   ·   Панель сеанса ⌘I";
                self->_hudSource.stringValue=@"RM10 HDMI";
                self->_hudColor.stringValue=@"H.265";
                self->_hudFPS.stringValue=self->_hudRate.stringValue=self->_hudRTT.stringValue=self->_hudTime.stringValue=@"—";
                [v takePresentationMS];
                self->_last=nowUS()/1e6;
                atomic_store(&presented,0); atomic_store(&applied,0);
                atomic_store(&completed,0); atomic_store(&colored,0);
                [v takeBytes];
                self->_stats.stringValue=@"H.265    Ожидание кадра…";
                [self updateMode];
                [self layout];
                [self input:nil];
                if (self->_fullscreen.state==NSControlStateValueOn &&
                    !(self->_window.styleMask & NSWindowStyleMaskFullScreen)) {
                    self->_enteredForSession=YES;
                    [self->_window toggleFullScreen:nil];
                }
            },^{ self->_transportReady=NO; self->_screen.forwarding=NO; }) : 21;
            [c close];
            if (startedRGB) {
                dispatch_sync(dispatch_get_main_queue(),^{
                    self->_inSession=NO;
                    self->_status.stringValue=@"Жду возврата 2304 × 1440 и DVBM…";
                    [self layout];
                });
            }
            BOOL restored=!startedRGB || [board waitForDVBM];
            dispatch_async(dispatch_get_main_queue(),^{
                if (!restored) self->_reconnect=NO;
                [self finish:board.problem ?: c.problem ?: (c.occupied ? @"RM10 занят другим сеансом" :
                    rc ? @"Ошибка запуска или потеря соединения" : @"Сеанс завершён")];
            });
        }
    });
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app {
    if (!_working) return NSTerminateNow;
    _quitting=YES;
    [self disconnect:nil];
    return NSTerminateLater;
}
- (BOOL)windowShouldClose:(NSWindow *)window { [NSApp terminate:nil]; return NO; }
- (void)applicationDidFinishLaunching:(NSNotification *)notification {
    NSMenu *main=[NSMenu new],*menu=[NSMenu new],*edit=[NSMenu new];
    [main addItemWithTitle:@"Prizma" action:nil keyEquivalent:@""].submenu=menu;
    [menu addItemWithTitle:@"О Prizma" action:@selector(orderFrontStandardAboutPanel:) keyEquivalent:@""];
    [menu addItem:NSMenuItem.separatorItem];
    NSMenu *session=[[NSMenu alloc] initWithTitle:@"Сеанс"];
    [main addItemWithTitle:session.title action:nil keyEquivalent:@""].submenu=session;
    _menuHUD=[session addItemWithTitle:@"Панель сеанса" action:@selector(panel:) keyEquivalent:@"i"];
    _menuHUD.target=self;
    _menuInput=[session addItemWithTitle:@"Передавать клавиатуру и мышь" action:@selector(input:) keyEquivalent:@"k"];
    _menuInput.target=self;
    _menuMode=[session addItemWithTitle:@"Адаптивный цвет" action:@selector(toggle:) keyEquivalent:@"9"];
    _menuMode.target=self;
    _fpsMenu=[[NSMenu alloc] initWithTitle:@"Показ на Mac"];
    [session addItemWithTitle:_fpsMenu.title action:nil keyEquivalent:@""].submenu=_fpsMenu;
    for (NSNumber *n in @[@60,@30,@20,@15]) {
        NSMenuItem *item=[_fpsMenu addItemWithTitle:[NSString stringWithFormat:@"%@ FPS",n]
            action:@selector(optionsChanged:) keyEquivalent:[NSString stringWithFormat:@"%ld",(long)_fpsMenu.numberOfItems+1]];
        item.target=self; item.tag=n.integerValue;
    }
    _pacingMenu=[[NSMenu alloc] initWithTitle:@"Показ кадров"];
    [menu addItemWithTitle:_pacingMenu.title action:nil keyEquivalent:@""].submenu=_pacingMenu;
    NSArray *names=@[@"Прогноз Metal · 0.10",@"Резервный буфер · 0.8",@"Полный экран Metal · 0.7",@"Display Link + VSync · 0.6",@"Display Link · 0.6",@"Адаптивный · 0.5",@"Сразу · 0.4",@"Базовый · 0.3"];
    for (NSInteger i=0;i<(NSInteger)names.count;++i) {
        NSMenuItem *item=[_pacingMenu addItemWithTitle:names[i] action:@selector(selectPacing:) keyEquivalent:@""];
        item.target=self;
        item.tag=RNPredict-i;
    }
    // Keep the lowest measured median and tail latency as the GUI default.
    [self selectPacing:[_pacingMenu itemWithTag:RNImmediate]];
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
    _window.delegate=self;
    _window.collectionBehavior=NSWindowCollectionBehaviorFullScreenPrimary;
    _screen=[[Screen alloc] initWithFrame:NSMakeRect(0,0,960,600)];
    _screen.videoSize=RNSize(@"auto");
    _screen.layer=[CAMetalLayer layer]; _screen.wantsLayer=YES;
    _home=[NSView new]; _bar=[NSView new];
    for (NSView *v in @[_screen,_home,_bar]) [_window.contentView addSubview:v];
    _home.frame=NSMakeRect(0,0,600,512);
    NSImageView *logo=[NSImageView imageViewWithImage:NSApp.applicationIconImage];
    logo.imageScaling=NSImageScaleProportionallyUpOrDown;
    logo.frame=NSMakeRect(-3,442,68,68);
    [_home addSubview:logo];
    fieldLabel(_home,@"Prizma",NSMakeRect(74,470,360,32),25,YES);
    fieldLabel(_home,@"RM10   ·   H.265   ·   Аппаратное декодирование",NSMakeRect(75,449,366,20),13,NO);
    _verify=[NSButton buttonWithTitle:@"Проверить" image:[NSImage imageWithSystemSymbolName:@"antenna.radiowaves.left.and.right" accessibilityDescription:nil] target:self action:@selector(verify:)];
    _verify.frame=NSMakeRect(449,455,150,34);
    _verify.toolTip=@"Проверить сопряжение и доступность RM10 без запуска видео";
    [_home addSubview:_verify];
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    _host=[NSTextField textFieldWithString:[defaults stringForKey:@"Host"] ?: @""];
    _host.delegate=self;
    _host.placeholderString=@"IPv4-адрес RM10";
    _host.accessibilityLabel=@"Адрес RM10";
    _host.bezelStyle=NSTextFieldRoundedBezel;
    _host.controlSize=NSControlSizeLarge;
    _host.font=[NSFont monospacedDigitSystemFontOfSize:16 weight:NSFontWeightRegular];
    _host.alignment=NSTextAlignmentCenter;
    _host.cell.usesSingleLineMode=YES;
    _host.frame=NSMakeRect(4,400,367,31);
    _host.target=self; _host.action=@selector(connect:);
    [(NSTextFieldCell *)_host.cell setSendsActionOnEndEditing:NO];
    [_home addSubview:_host];
    _start=[NSButton buttonWithTitle:@"Подключиться" target:self action:@selector(connect:)];
    _start.controlSize=NSControlSizeLarge;
    _start.bezelColor=NSColor.controlAccentColor;
    _start.keyEquivalent=@"\r";
    _start.frame=NSMakeRect(378,395,222,44);
    [_home addSubview:_start];
    NSBox *group=[NSBox new];
    group.boxType=NSBoxCustom;
    group.titlePosition=NSNoTitle;
    group.borderWidth=1;
    group.cornerRadius=14;
    group.fillColor=NSColor.controlBackgroundColor;
    group.borderColor=NSColor.separatorColor;
    group.contentViewMargins=NSZeroSize;
    group.frame=NSMakeRect(4,116,592,257);
    [_home addSubview:group];
    NSView *body=group.contentView;
    _preset=[self popup:body label:@"Профиль" y:208 titles:@[@"Свой",@"Максимум",@"Баланс",@"Экономия"] tags:@[@0,@1,@2,@3]];
    [_preset itemAtIndex:0].enabled=NO;
    _preset.autoenablesItems=NO;
    _preset.toolTip=@"Максимум — 60 FPS и 60 Мбит/с. Баланс — 60 и 30. Экономия — 30 и 10. HDMI не меняется.";
    NSMutableArray *modes=[NSMutableArray arrayWithObject:@"Авто · текущий сигнал"];
    for (NSString *token in RNResolutions()) {
        CGSize size=RNSize(token);
        [modes addObject:[NSString stringWithFormat:@"%@   ·   %@",RNSizeTitle(size),
            (int)size.width*10==(int)size.height*16 ? @"16:10" : @"16:9"]];
    }
    _resolution=[self popup:body label:@"Разрешение HDMI" y:160 titles:modes tags:@[@0,@1,@2,@3,@4]];
    NSString *saved=RNResolution([defaults stringForKey:@"HDMIMode"]);
    [_resolution selectItemAtIndex:[saved isEqual:@"auto"] ? 0 : (NSInteger)[RNResolutions() indexOfObject:saved]+1];
    _fps=[self popup:body label:@"Показ на Mac" y:112 titles:@[@"60 FPS",@"30 FPS",@"20 FPS",@"15 FPS"] tags:@[@60,@30,@20,@15]];
    [_fps selectItemWithTag:RNDisplayFPS([defaults integerForKey:@"DisplayFPS"])];
    _fps.toolTip=@"Лимит показа на Mac. Сервер передаёт поток с частотой до 60 FPS.";
    _bitrate=[self popup:body label:@"Битрейт H.265" y:64 titles:@[@"60 Мбит/с",@"50 Мбит/с",@"40 Мбит/с",@"30 Мбит/с",@"20 Мбит/с",@"10 Мбит/с"] tags:@[@60,@50,@40,@30,@20,@10]];
    [_bitrate selectItemWithTag:RNMbps([defaults integerForKey:@"VideoMbps"])];
    _bitrate.toolTip=@"Запрос к серверу при подключении. Фактический поток зависит от изображения и ограничений RM10.";
    _detail=[self popup:body label:@"Режим цвета" y:16
        titles:@[@"Авто · по потоку",@"4:2:0 · базовый",@"Adaptive 4:2:2",@"4:4:4 · 1080p RGB",@"4:4:4 · 1440p RGB"]
        tags:@[@0,@420,@422,@444,@445]];
    _detail.autoenablesItems=NO;
    _detail.toolTip=@"Между 4:2:2 и 4:4:4 приложение переподключается. Авто и 4:2:0 меняют обработку только на Mac.";
    RNChroma preference=[defaults objectForKey:@"ChromaMode"] ?
        RNChromaPref([defaults integerForKey:@"ChromaMode"]) :
        ([defaults boolForKey:@"BaseOnly"] ? RNBase : RNChromaAuto);
    [_detail selectItemWithTag:preference];
    _preferredLayer=preference==RNBase ? RNChromaAuto : preference;
    for (int i=0;i<4;i++) {
        NSBox *rule=[NSBox new]; rule.boxType=NSBoxSeparator;
        rule.frame=NSMakeRect(18,57+48*i,554,1);
        [body addSubview:rule];
    }
    _hint=fieldLabel(_home,@"",NSMakeRect(7,74,587,36),13,NO);
    _viewOnly=[NSButton checkboxWithTitle:@"Только просмотр" target:self action:@selector(input:)];
    _fullscreen=[NSButton checkboxWithTitle:@"На весь экран" target:self action:@selector(optionsChanged:)];
    _viewOnly.state=[defaults boolForKey:@"ViewOnly"];
    _fullscreen.state=[defaults boolForKey:@"EnterFullscreen"];
    _viewOnly.frame=NSMakeRect(6,44,182,27);
    _fullscreen.frame=NSMakeRect(435,44,159,27);
    for (NSButton *b in @[_viewOnly,_fullscreen]) [_home addSubview:b];
    _status=label(RNSessionTip,13,NSFontWeightRegular,NSColor.secondaryLabelColor);
    _status.frame=NSMakeRect(0,0,600,38);
    [_home addSubview:_status];
    _bar.frame=NSMakeRect(0,0,780,48);
    _bar.appearance=[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    symbolButton(_bar,self,@selector(panel:),@"chart.bar.fill",@"Панель сеанса  ⌘I",NSMakeRect(8,10,28,28));
    _stats=label(@"",13,NSFontWeightMedium,NSColor.secondaryLabelColor);
    _stats.font=[NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightMedium];
    _stats.maximumNumberOfLines=1;
    _stats.alignment=NSTextAlignmentLeft;
    _stats.frame=NSMakeRect(43,12,286,22);
    [_bar addSubview:_stats];
    _liveFPS=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(330,7,102,32) pullsDown:NO];
    _liveFPS.accessibilityLabel=@"Лимит FPS на Mac";
    for (NSMenuItem *item in _fps.itemArray) {
        [_liveFPS addItemWithTitle:item.title]; _liveFPS.lastItem.tag=item.tag;
    }
    _liveFPS.target=self; _liveFPS.action=@selector(optionsChanged:);
    _adaptive=[NSButton checkboxWithTitle:@"Адаптивный" target:self action:@selector(toggle:)];
    _adaptive.toolTip=_detail.toolTip;
    _input=[NSButton checkboxWithTitle:@"Ввод" target:self action:@selector(input:)];
    _input.state=![defaults boolForKey:@"ViewOnly"];
    NSButton *stop=[NSButton buttonWithTitle:@"Отключиться" target:self action:@selector(disconnect:)];
    _adaptive.frame=NSMakeRect(446,11,127,26);
    _input.frame=NSMakeRect(576,11,63,26);
    stop.frame=NSMakeRect(641,7,133,34);
    for (NSView *b in @[_liveFPS,_adaptive,_input,stop]) { b.autoresizingMask=NSViewMinXMargin; [_bar addSubview:b]; }
    [self buildPanel];
    _menuInput.state=_hudInput.state=_input.state;
    setAdaptive(preference!=RNBase);
    [self updateOptions];
    [self layout];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_host.stringValue.length?_start:_host];
    [NSApp activate];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(refresh:) userInfo:nil repeats:YES];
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
        if ([NSBundle.mainBundle.bundleIdentifier isEqual:@"local.mindw0rk.Prizma"]) importLegacySettings();
        if (argc==2 && !strcmp(argv[1],"--check")) {
            Control *c=[[Control alloc] initWithHost:[NSUserDefaults.standardUserDefaults stringForKey:@"Host"]];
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
