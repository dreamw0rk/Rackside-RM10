// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"
#import "DisplayColor.h"
#import "HDMI.h"
#import "Surface.h"
#import "Displays.h"
#import "Profiles.h"
#import "ConnectionSidebar.h"
#import "ProfileRoute.h"
#import "KeyboardPanels.h"
#import "Rate.h"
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

@interface App : NSObject <NSApplicationDelegate,NSWindowDelegate,NSTextFieldDelegate,NSMenuDelegate,NSMenuItemValidation>
@end
@implementation App {
    RNProfiles *_profiles;
    RNConnectionSidebar *_sidebar;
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
    NSButton *_verify,*_start,*_adaptive,*_input,*_viewOnly,*_fullscreen;
    NSPopUpButton *_preset,*_resolution,*_fps,*_bitrate,*_liveFPS;
    NSTextField *_hint;
    NSMenu *_fpsMenu,*_inputMenu,*_scrollMenu,*_displayMenu;
    NSMenuItem *_macMenu,*_pasteMenu,*_bindingsItem;
    NSMenu *_bindings;
    NSButton *_displayButton,*_audio;
    BOOL _movingDisplay,_transitioning;
    Video *_video;
    BOOL _enteredForSession, _transportReady, _showHUD;
    NSVisualEffectView *_hud;
    NSTextField *_hudSource, *_hudFPS, *_hudRate, *_hudRTT, *_hudTime, *_hudColor;
    NSPopUpButton *_hudLimit;
    NSButton *_hudInput;
    NSPopUpButton *_detail, *_hudAdaptive, *_hudRateLimit;
    RNChroma _preferredLayer;
    unsigned _requestMbps;
    unsigned _rttFloor;
    NSMenuItem *_menuInput, *_menuHUD;
    NSMenuItem *_menuMode;
    NSMenu *_pacingMenu;
    RNDisplayPolicy _mode;
    BOOL _inSession,_working,_quitting,_rgbSession,_reconnect,_rgbApproved;
    NSInteger _previousResolution;
    NSMenuItem *_recoveryMenu,*_qualityMenu,*_cursorMenu,*_audioMenu;
    NSTextField *_pipeline[4];
    RNReconnectState _retry;
    RNQuality _quality;
    RNNetwork _network;
    RNRate *_rate;
    Control *_control;
    RNHistory *_history;
    NSPanel *_graphs;
    RNPalette *_palette;
    NSMenu *_sessionMenu,*_imageMenu;
    RNSourceColor _sourceColor;
    NSMenuItem *_iccStatus;
    NSMenuItem *_betterChroma,*_rateMenu,*_imageStatus;
    unsigned _sharpness,_scaleMode;
    BOOL _fitsPixels,_retina;
    BOOL _awaitDVBM;
    BOOL _cancelled,_recovering,_sleeping,_didConnect,_fallback,_wakeDisconnect;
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
- (NSPopUpButton *)popup:(NSView *)parent label:(NSString *)name y:(int)y titles:(NSArray *)titles tags:(NSArray *)tags {
    NSArray *symbols=@[@"slider.horizontal.3",@"display",@"speedometer",@"waveform.path.ecg",@"paintpalette"];
    NSImageView *glyph=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:symbols[(172-y)/39] accessibilityDescription:nil]];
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
    _showHUD=!_showHUD;
    _menuHUD.state=_showHUD;
    [self layout];
    [_window makeFirstResponder:_screen];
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
        if (app->_inSession) [app->_window makeFirstResponder:app->_screen];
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
    BOOL solo=_scaleMode!=2 && full && _fullReady && _mode==RNSurface && !_showHUD;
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
    [_hud setFrameOrigin:NSMakePoint(round((s.width-620)/2),MAX(4,s.height-330))];
    _home.hidden=_inSession;
    _sidebar.hidden=_inSession;
    if (!solo) _window.backgroundColor=_inSession ? NSColor.blackColor : NSColor.windowBackgroundColor;
    _screen.hidden=!_inSession;
    if (!solo) {
        CGFloat side=MIN(272,MAX(172,s.width-624));
        _sidebar.frame=NSMakeRect(0,0,side,s.height);
        _home.frame=NSMakeRect(side+round((s.width-side-600)/2),round((s.height-512)/2),600,512);
        _bar.frame=NSMakeRect(0,0,s.width,48);
        CGFloat footer=full ? 0 : 48;
        NSRect bounds=NSMakeRect(0,footer,s.width,s.height-footer);
        NSRect fit=RNFitRect(bounds,size);
        _screen.frame=NSMakeRect(round(fit.origin.x),round(fit.origin.y),round(fit.size.width),round(fit.size.height));
        NSRect pixels=RNNativePixels(bounds,size,_window.backingScaleFactor);
        _fitsPixels=_scaleMode==2 && !NSIsEmptyRect(pixels);
        if (_fitsPixels) _screen.frame=pixels;
    }
    _screen.cursorExclusion=_hud.hidden ? NSZeroRect : [_screen convertRect:_hud.bounds fromView:_hud];
    CGSize drawable=size;
    if (RNWantsSpatial(_scaleMode) && (_scaleMode==RNUltraHD || !_window.inLiveResize))
        drawable=RNOutputSize(size,_screen.bounds.size,_window.backingScaleFactor,_scaleMode);
    _retina=!CGSizeEqualToSize(drawable,size);
    ((CAMetalLayer *)_screen.layer).drawableSize=drawable;
}
- (void)windowDidChangeBackingProperties:(NSNotification *)n { [self layout]; }
- (void)windowDidEndLiveResize:(NSNotification *)n { [self layout]; }
- (void)windowDidResize:(NSNotification *)n { [self layout]; }
- (void)installKeyboardCommands {
    _pasteMenu=[_inputMenu addItemWithTitle:@"Ввести текст с Mac…" action:@selector(pasteFromMac:) keyEquivalent:@"v"];
    _pasteMenu.keyEquivalentModifierMask=NSEventModifierFlagCommand|NSEventModifierFlagShift;
    _pasteMenu.target=self;
    _pasteMenu.image=[NSImage imageWithSystemSymbolName:@"doc.on.clipboard" accessibilityDescription:nil];
    _pasteMenu.toolTip=@"Набрать текст из буфера Mac через клавиатуру RM10 после подтверждения.";
    [_inputMenu addItemWithTitle:@"Остановить ввод текста" action:@selector(stopTyping:) keyEquivalent:@""].target=self;
    [_inputMenu addItem:NSMenuItem.separatorItem];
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
    if (_transportReady) [_window makeFirstResponder:_screen];
}
- (void)stopTyping:(id)sender { [_screen cancelTyping]; }
- (BOOL)restoreTypingFocus {
    if (!NSApp.active || !_window.visible || _window.miniaturized ||
        (NSApp.keyWindow && NSApp.keyWindow!=_window)) return NO;
    if (!_window.keyWindow) [_window makeKeyWindow];
    return _window.keyWindow && [_window makeFirstResponder:_screen];
}
- (void)pasteFromMac:(id)sender {
    if (!_video || !_transportReady || _screen.typing || ![_screen active] || NSApp.modalWindow) return;
    Video *session=_video;
    [_screen releaseAll];
    // Never inspect the clipboard when validating a menu or monitoring input.
    NSPasteboard *board=NSPasteboard.generalPasteboard;
    NSInteger revision=board.changeCount;
    NSString *text=[board stringForType:NSPasteboardTypeString];
    if (session!=_video || !_transportReady || !_screen.forwarding || board.changeCount!=revision) return;
    RNTypingDialog *dialog=[[RNTypingDialog alloc] initWithText:text
        host:[_profiles stringForKey:@"Host"] settings:_profiles.settings];
    if ([dialog.alert runModal]!=NSAlertFirstButtonReturn || !dialog.plan.count) return;
    if (revision!=board.changeCount || session!=_video || !_transportReady || !_screen.forwarding ||
        ![self restoreTypingFocus]) {
        NSBeep();
        return;
    }
    NSDictionary *preferences=dialog.preferences;
    if ([_screen startTyping:dialog.plan rate:[preferences[@"TypingRate"] integerValue]])
        [_profiles update:preferences];
    else NSBeep();
}
- (void)buildInputMenu:(NSMenu *)main {
    _inputMenu=[[NSMenu alloc] initWithTitle:@"Ввод"];
    [main addItemWithTitle:_inputMenu.title action:nil keyEquivalent:@""].submenu=_inputMenu;
    [self installKeyboardCommands];
    _macMenu=[_inputMenu addItemWithTitle:@"Сочетания ⌘ как Ctrl" action:@selector(sessionPreference:) keyEquivalent:@""];
    _macMenu.target=self;
    _macMenu.representedObject=@"MacShortcuts";
    _macMenu.toolTip=@"⌘A, C, V, X, Z, F и S · ⇧⌘Z для повтора. Буфер обмена остаётся на удалённом компьютере.";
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
        @[@(RNRemoteBreak),@"Ctrl + Alt + Pause"],@[@(RNChangeLanguage),@"Win + Пробел"],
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
    if (_transportReady) [_window makeFirstResponder:_screen];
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
        [@"RM10   ·   H.265   ·   " stringByAppendingString:_autoReason] :
        @"RM10   ·   H.265   ·   Аппаратное декодирование";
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
    return _profilePicker.enabled && !_working && !_inSession && !_transportReady && !_recovering &&
        !_reconnect && !_movingDisplay && !_transitioning && !_quitting && !NSApp.modalWindow;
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
    _host.stringValue=[_profiles stringForKey:@"Host"] ?: @"";
    [self applyProfile];
}
- (void)applyProfile {
    _sourceColor=RNValidSourceColor([_profiles integerForKey:@"SourceColor"]);
    _scaleMode=(unsigned)[_profiles integerForKey:@"ScaleMode"];
    if (_scaleMode>RNUltraHD) _scaleMode=RNRetinaAuto;
    _sharpness=(unsigned)[_profiles integerForKey:@"Sharpness"];
    if (_sharpness>75 || _sharpness%25) _sharpness=0;
    _betterChroma.state=[_profiles boolForKey:@"BetterChroma"];
    _rateMenu.state=[_profiles boolForKey:@"AdaptiveBitrate"];
    [self applyImage];
    _profilePicker.selectedSegment=_profiles.active;
    [self updateProfileLabels];
    for (NSMenuItem *item in _profileMenu.itemArray)
        if (item.action==@selector(changeProfile:)) item.state=item.tag==_profiles.active;
    [self refreshConnection];
    _rgbApproved=NO;
    _previousResolution=0;
    NSInteger extra=(NSInteger)RNResolutions().count+2;
    if (_resolution.numberOfItems>extra) [_resolution removeItemAtIndex:extra];
    NSString *mode=[_profiles stringForKey:@"HDMIMode"];
    NSString *saved=RNResolution(mode);
    [_resolution selectItemAtIndex:[mode isEqual:@"display"] ? extra-1 :
        [saved isEqual:@"auto"] ? 0 : (NSInteger)[RNResolutions() indexOfObject:saved]+1];
    [_fps selectItemWithTag:RNDisplayFPS([_profiles integerForKey:@"DisplayFPS"])];
    [_bitrate selectItemWithTag:RNMbps([_profiles integerForKey:@"VideoMbps"])];
    RNChroma preference=_profiles.settings[@"ChromaMode"] ?
        RNChromaPref([_profiles integerForKey:@"ChromaMode"]) :
        ([_profiles boolForKey:@"BaseOnly"] ? RNBase : RNChromaAuto);
    [_detail selectItemWithTag:preference];
    _preferredLayer=preference==RNBase ? RNChromaAuto : preference;
    _fullscreen.state=[_profiles boolForKey:@"EnterFullscreen"];
    _input.state=![_profiles boolForKey:@"ViewOnly"];
    [self input:nil];
    for (NSMenuItem *item in @[_recoveryMenu,_qualityMenu,_cursorMenu,_audioMenu,_macMenu])
        item.state=[_profiles boolForKey:item.representedObject];
    _audio.state=_audioMenu.state;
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
    setAdaptive(_detail.selectedTag!=RNBase);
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
    [_window makeFirstResponder:_screen];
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
    if (!_working && _resolution) [self updateMode];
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
    if (n.object==_window && _screen) [_window invalidateCursorRectsForView:_screen];
}
- (void)windowDidResignKey:(NSNotification *)n {
    [_screen releaseAll];
    if (_screen) [_window invalidateCursorRectsForView:_screen];
}
- (void)applicationDidResignActive:(NSNotification *)n { [_screen releaseAll]; }
- (NSString *)resolution {
    NSInteger selected=_resolution.indexOfSelectedItem;
    if (selected==(NSInteger)RNResolutions().count+1) {
        NSString *key=[_profiles stringForKey:@"SessionDisplay"];
        NSScreen *screen=key.length ? RNFindDisplay(key) : (_window.screen ?: NSScreen.mainScreen);
        return RNMatchDisplay(RNDisplayPixels(screen));
    }
    return selected>0 && selected<=(NSInteger)RNResolutions().count ? RNResolutions()[selected-1] : @"auto";
}
- (BOOL)canChoose:(RNChroma)mode size:(CGSize)size {
    return mode==RNChromaAuto || mode==RNBase || (size.width!=3440 && RNChromaForSize(size,mode)==mode);
}
- (void)updateMode {
    RNChroma choice=RNChromaPref(_detail.selectedTag);
    // Temporary RGB never writes a persistent 1080p EDID. Restore the
    // saved display selection when leaving this mode on the home page.
    BOOL temporary=RNRGB(choice);
    NSInteger extra=(NSInteger)RNResolutions().count+2;
    if (temporary && _resolution.numberOfItems==extra) {
        _previousResolution=_resolution.indexOfSelectedItem;
        [_resolution addItemWithTitle:@"1920 × 1080 · на сеанс"];
        [_resolution selectItemAtIndex:extra];
    } else if (!temporary && _resolution.numberOfItems==extra+1) {
        [_resolution removeItemAtIndex:extra];
        [_resolution selectItemAtIndex:_previousResolution];
    }
    if (temporary) [_resolution itemAtIndex:extra].title=choice==RNWide444 ?
        @"2304 × 1440 · на сеанс" : @"1920 × 1080 · на сеанс";
    _resolution.enabled=!_working && !temporary;
    BOOL automatic=[self.resolution isEqual:@"auto"];
    CGSize selected=RNSize(self.resolution);
    if (!_inSession && selected.width==3440 && choice==RNAdaptive422) {
        choice=RNChromaAuto;
        [_detail selectItemWithTag:choice];
    }
    for (NSMenuItem *item in _detail.itemArray)
        item.enabled=automatic || RNRGB(item.tag) || [self canChoose:item.tag size:selected];
    for (NSMenuItem *item in _hudAdaptive.itemArray)
        item.enabled=[self canChoose:item.tag size:_screen.videoSize] ||
            (RNRGB(item.tag) && (RNCanColor(_screen.videoSize) || _rgbSession)) ||
            (item.tag==RNAdaptive422 && _rgbSession);
    [_hudAdaptive selectItemWithTag:[self canChoose:choice size:_screen.videoSize] ? choice : RNBase];
    CGSize current=_inSession ? _screen.videoSize : selected;
    RNChroma available=current.width==3440 ? RNBase : RNChromaForSize(current,RNChromaAuto);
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
        else if (selected.width==3440)
            _hint.stringValue=@"3440 × 1440 · 40 Гц. Полный кадр H.265 4:2:0 без DVBM.";
        else if (_resolution.selectedTag==6 && automatic && [[_profiles stringForKey:@"SessionDisplay"] isEqual:RNAutoExternal])
            _hint.stringValue=@"Выберите дисплей внизу окна или оставьте текущий сигнал HDMI.";
        else if (_resolution.selectedTag==6)
            _hint.stringValue=automatic ? @"Нет подходящего дисплея. Сохраним текущий сигнал HDMI." :
                [NSString stringWithFormat:@"При подключении — %@ · 60 Гц. Перенос окна не меняет HDMI.", RNSizeTitle(selected)];
        else if (choice==RNAdaptive422)
            _hint.stringValue=@"Нужна поддержка DVBM 4:2:2 для этого разрешения на RM10.";
        else if (automatic && _profiles.active==RNVPN)
            _hint.stringValue=@"Профиль VPN сохраняет сигнал HDMI. Сетевое подключение управляется в macOS.";
        else if (automatic)
            _hint.stringValue=@"Авто оставляет текущий сигнал HDMI. Лимит FPS действует только на Mac.";
        else if (available==RNAdaptive422 && choice!=RNBase)
            _hint.stringValue=@"Смена HDMI через SSH. Наличие 4:2:2 зависит от прошивки RM10.";
        else
            _hint.stringValue=@"Смена HDMI через SSH. Будет использован базовый цвет 4:2:0.";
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
    _quality=(RNQuality){0};
    setAdaptive(choice!=RNBase);
    [_video setDisplayFPS:RNDisplayFPS(_fps.selectedTag)];
    [self updateMode];
    NSMutableDictionary *changes=[@{@"ChromaMode":@(choice),@"BaseOnly":@(choice==RNBase),
        @"DisplayFPS":@(RNDisplayFPS(_fps.selectedTag)),@"VideoMbps":@(RNMbps(_bitrate.selectedTag)),
        @"EnterFullscreen":@(_fullscreen.state==NSControlStateValueOn)} mutableCopy];
    if (!RNRGB(choice)) changes[@"HDMIMode"]=_resolution.selectedTag==6 ? @"display" : self.resolution;
    [_profiles update:changes];
    if (!_inSession) _status.stringValue=RNSessionTip;
    [self updateOptions];
    if (_inSession) [_window makeFirstResponder:_screen];
}
- (void)editingEnabled:(BOOL)enabled {
    _sidebar.enabled=enabled;
    [self refreshConnection];
    for (NSControl *control in @[_automatic,_profilePicker,_host,_verify,_start,_preset,_resolution,_bitrate,_fps,_detail,_viewOnly,_fullscreen,_audio])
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
    if (item.action==@selector(addConnection:) || item.action==@selector(findConnection:))
        return [self canChangeProfile] && !_sleeping;
    if (item.action==@selector(commands:)) return _window.visible && !NSApp.modalWindow && !_transitioning;
    if (item.action==@selector(changeProfile:) || item.action==@selector(toggleAutomatic:)) return [self canChangeProfile];
    if (item.action==@selector(startFromMenu:)) return [self canChangeProfile] && _start.enabled && !_sleeping;
    if (item.action==@selector(stopFromMenu:)) return (_inSession || _recovering) && !NSApp.modalWindow;
    if (item==_pasteMenu || item.action==@selector(runBinding:))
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
    if (item==_audioMenu) return !_working;
    if (item==_menuHUD || item==_menuInput) return _transportReady;
    if (item==_menuMode) return _adaptive.enabled && (!_working || _transportReady);
    if (item.menu==_fpsMenu) return !_working || _inSession;
    if (item.action==@selector(disconnect:)) return _inSession || _recovering;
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
    if (sender) [_profiles update:@{@"ViewOnly":@(_viewOnly.state==NSControlStateValueOn)}];
    _menuInput.state=_hudInput.state=_input.state;
    _screen.forwarding=_transportReady && _input.state==NSControlStateValueOn;
    if (_inSession) [_window makeFirstResponder:_screen];
}
static NSString *distribution(RNMetric *m) {
    if (!m->count) return @"—";
    return [NSString stringWithFormat:@"%.1f/%.1f",RNPercentile(m,50),RNPercentile(m,95)];
}
- (void)audioChanged:(NSButton *)sender {
    if (!_working && sender.state!=_audioMenu.state) [self sessionPreference:_audioMenu];
    sender.state=_audioMenu.state;
}
- (void)sessionPreference:(NSMenuItem *)sender {
    sender.state=!sender.state;
    if (sender==_audioMenu) _audio.state=sender.state;
    [_profiles update:@{sender.representedObject:@(sender.state==NSControlStateValueOn)}];
    if (sender==_betterChroma) [self applyImage];
    if (sender==_rateMenu && !sender.state) {
        _rateMenu.title=@"Адаптивный битрейт DVBM";
        [_rate sample:NO rtt:-1 variation:0 gaps:0 frames:0 traffic:(RNTraffic){0}];
    }
    if (sender==_cursorMenu) _screen.localCursor=sender.state;
    if (sender==_macMenu || sender.menu==_scrollMenu) [self applyInputPreferences];
    if (sender==_qualityMenu && !sender.state) {
        _network=(RNNetwork){0};
        if (_quality.base && _transportReady) setAdaptive(_detail.selectedTag!=RNBase);
        _quality=(RNQuality){0};
    }
    if (sender==_recoveryMenu && !sender.state && _recovering) [self disconnect:nil];
}
- (void)powerChange:(NSNotification *)note {
    _sleeping=[note.name isEqual:NSWorkspaceWillSleepNotification];
    [self observeProfileChanges];
    if (_sleeping && _transportReady) {
        _wakeDisconnect=YES;
        _transportReady=NO;
        _screen.forwarding=NO;
        atomic_store(&stopping,true);
    }
}
- (BOOL)queueRecovery {
    if (_cancelled || _quitting || _reconnect || !_recoveryMenu.state || !_didConnect) return NO;
    unsigned delay=RNNextDelay(&_retry);
    if (!delay) return NO;
    _recovering=YES;
    [self updateStatusIcon];
    _retryDue=nowUS()+delay*1000000ull;
    _screen.forwarding=NO;
    _inSession=_transportReady=_showHUD=_rgbSession=NO;
    _menuHUD.state=NSControlStateValueOff;
    _movingDisplay=NO;
    [_palette.panel close];
    _rate=nil;
    _control=nil;
    _rateMenu.title=@"Адаптивный битрейт DVBM";
    _rateMenu.toolTip=@"При перегрузке снижает битрейт. С обновлённым DVBM временно отключает дополнительный цвет и уменьшает ключевые кадры. Требуется SSH.";
    _history.status=@"Соединение прервано · ожидание восстановления";
    _imageStatus.title=@"Настройки сохраняются в профиле";
    _video=nil;
    _input.state=NSControlStateValueOff;
    [self input:nil];
    _start.enabled=YES;
    _start.title=@"Отменить";
    _status.stringValue=[NSString stringWithFormat:@"Связь прервалась. Повтор %u из %u через %u с · ⌘D для отмены",_retry.tries,RNMaxRetries,delay];
    [self layout];
    return YES;
}
- (void)refresh:(id)sender {
    if (_automatic.state && !_working && !_sleeping && nowUS()>=_autoDue) {
        if (_autoPending || !_routeWatch) [self resolveProfile];
        if (!_routeWatch) _autoDue=nowUS()+10000000; // route events unavailable
    }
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
    BOOL rttOK=![_hudRTT.stringValue isEqual:@"—"];
    double client=RNPercentile(&b.stages[RNClient],95);
    BOOL supported=!_rgbSession && _screen.videoSize.width!=3440;
    RNTraffic traffic=RNTakeTraffic();
    if (supported)
        [_rate sample:_rateMenu.state rtt:rttOK?(int)rtt:-1 variation:variance gaps:b.gaps
                frames:b.arrived traffic:traffic];
    NSString *rateStatus=_rateMenu.state && !supported ? @"Автобитрейт доступен в DVBM" : _rate.status;
    _history.status=_rateMenu.state && supported ?
        [NSString stringWithFormat:@"%@ · RTP %u пакетов, %.1f Мбит/с",rateStatus ?: @"",traffic.packets,traffic.bytes*8.0/1e6/dt] : (rateStatus ?: @"");
    _rateMenu.toolTip=_rateMenu.state ? _history.status : @"При перегрузке снижает битрейт. С обновлённым DVBM временно отключает дополнительный цвет и уменьшает ключевые кадры. Требуется SSH.";
    _rateMenu.title=_rateMenu.state && (!supported || _rate.unavailable) ?
        @"Адаптивный битрейт DVBM · недоступен" : @"Адаптивный битрейт DVBM";
    if (_rate.target) _hudColor.stringValue=[NSString stringWithFormat:@"%.1f Мбит/с · %@",_rate.target/1000.,chroma];
    CGSize output=((CAMetalLayer *)_screen.layer).drawableSize;
    NSString *detail=[NSString stringWithFormat:@"%@ · %.0f × %.0f",
        _video.spatialActive?@"MetalFX":@"Обычное увеличение",output.width,output.height];
    _imageStatus.title=_scaleMode==2 ? (_fitsPixels?@"Масштаб 1:1":@"Вписано · увеличьте окно для 1:1") :
        RNWantsSpatial(_scaleMode) ? (_retina ? detail :
                        @"Вписано · увеличение не требуется") : @"По размеру окна";
    _stats.toolTip=[NSString stringWithFormat:@"%@\n%@\n%@",_stats.toolTip,_history.status,_imageStatus.title];
    [_history append:(RNSample){t,{rttOK?(double)rtt:-1,rttOK?(double)variance:-1,b.gaps,
        RNPercentile(&b.stages[RNDecode],95),RNPercentile(&b.stages[RNGPU],95),RNPercentile(&b.stages[RNShown],95),
        b.arrived/dt,shown?frames/dt:-1,rate}}];
    unsigned rttExtra=0;
    if (rttOK) {
        if (!_rttFloor || rtt<_rttFloor) _rttFloor=rtt;
        rttExtra=rtt>_rttFloor ? rtt-_rttFloor : 0;
    }
    BOOL rateManaged=_rateMenu.state && supported && !_rate.unavailable;
    BOOL networkPressure=!rateManaged && (b.gaps>=2 || (rttOK && (rttExtra>=25 || variance>15)));
    BOOL pressure=networkPressure || b.stalls>=8 || client>11;
    BOOL healthy=b.arrived>0 && client>=0 && client<8 && !b.gaps && b.stalls<4 && (!rttOK || (rttExtra<10 && variance<10));
    RNNetworkStep(&_network,_qualityMenu.state && !rateManaged,networkPressure,healthy,_requestMbps);
    BOOL wasBase=_quality.base;
    BOOL base=RNQualityStep(&_quality,_qualityMenu.state && !rateManaged && layer!=RNBase,pressure,healthy);
    if (base!=wasBase) setAdaptive(!base && layer!=RNBase);
    _pipeline[0].stringValue=[NSString stringWithFormat:@"мс · p50/p95     RM10 %@     Сборка пакетов %@",distribution(&b.stages[RNHost]),distribution(&b.stages[RNAssembly])];
    _pipeline[0].toolTip=@"RM10 от метки источника до пакетизации. Сборка от первого пакета кадра до готовности декодера. RTT измеряется отдельно.";
    _pipeline[1].stringValue=[NSString stringWithFormat:@"Декодер %@     Очередь Metal %@     GPU %@",distribution(&b.stages[RNDecode]),distribution(&b.stages[RNQueue]),distribution(&b.stages[RNGPU])];
    NSString *spread=rttOK ? [NSString stringWithFormat:@"%u мс",variance] : @"—";
    _pipeline[2].stringValue=[NSString stringWithFormat:@"Приём → GPU %@    Приём → показ %@    Разброс RTT %@",distribution(&b.stages[RNClient]),distribution(&b.stages[RNShown]),spread];
    _pipeline[3].stringValue=[NSString stringWithFormat:@"Вход %.1f FPS    Пропуски %u    Паузы >25 мс %u    %@",b.arrived/dt,b.gaps,b.stalls,
        base?@"Авто · 4:2:0":_fallback?@"После обрыва · DVBM":_qualityMenu.state?@"Автокачество":@"Вручную"];
    _last=t;
}
- (void)disconnect:(id)sender {
    _cancelled=YES;
    if (_retryDue) {
        _retryDue=0;
        [self finish:@"Восстановление отменено"];
        return;
    }
    _transportReady=NO;
    _screen.forwarding=NO;
    atomic_store(&stopping,true);
}
- (void)finish:(NSString *)text {
    _inSession=_working=_transportReady=_showHUD=NO;
    _recovering=_didConnect=_fallback=_wakeDisconnect=_awaitDVBM=NO;
    _input.state=![_profiles boolForKey:@"ViewOnly"];
    [self input:nil];
    _retryDue=0;
    _menuHUD.state=NSControlStateValueOff;
    _window.title=@"Prizma";
    _screen.forwarding=NO;
    _movingDisplay=NO;
    [_palette.panel close];
    _rate=nil;
    _control=nil;
    _rateMenu.title=@"Адаптивный битрейт DVBM";
    _rateMenu.toolTip=@"При перегрузке снижает битрейт. С обновлённым DVBM временно отключает дополнительный цвет и уменьшает ключевые кадры. Требуется SSH.";
    _history.status=@"Сеанс завершён · последние измерения";
    _imageStatus.title=@"Настройки сохраняются в профиле";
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
    if (!_transitioning && _enteredForSession && (_window.styleMask & NSWindowStyleMaskFullScreen)) [_window toggleFullScreen:nil];
    _enteredForSession=NO;
    _start.title=@"Подключиться";
    _status.stringValue=text;
    [self layout];
    [_window makeFirstResponder:_start];
    if (_quitting) [NSApp replyToApplicationShouldTerminate:YES];
}
- (void)refreshConnection {
    NSString *host=[_profiles stringForKey:@"Host"];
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
- (void)quickConnect:(id)sender {
    if (!_working && _start.enabled) [self connect:sender];
}
- (void)connect:(id)sender {
    if (_working) { if (_recovering) [self disconnect:nil]; return; }
    BOOL resume=_recovering;
    if (!resume) {
        _retry=(RNReconnectState){0};
        _network=(RNNetwork){0};
        _didConnect=_fallback=_awaitDVBM=NO;
    }
    BOOL requireDVBM=resume && _awaitDVBM;
    _cancelled=_wakeDisconnect=NO;
    _quality=(RNQuality){0};
    BOOL approved=_rgbApproved;
    _rgbApproved=NO;
    NSString *ip=[_host.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    Control *c=[[Control alloc] initWithHost:ip];
    if (!c) { _status.stringValue=@"Укажите локальный IPv4-адрес RM10"; return; }
    NSString *pin=nil;
    c.wantsAudio=_audioMenu.state==NSControlStateValueOn;
    if (resume && !c.paired) { [self finish:@"Для восстановления требуется прежнее сопряжение"]; return; }
    if (!c.paired) {
        char *digits=LiGeneratePairingPin();
        if (!digits) return;
        pin=@(digits);
        LiFreePairingPin(digits);
        NSAlert *a=[NSAlert new];
        a.messageText=[NSString stringWithFormat:@"Сопряжение с %@  ·  %@",ip,pin];
        a.informativeText=@"Нажмите «Продолжить», затем введите PIN на экране RM10 и нажмите OK. На ввод есть 45 секунд.";
        [a addButtonWithTitle:@"Продолжить"];
        [a addButtonWithTitle:@"Отмена"];
        if ([a runModal]!=NSAlertFirstButtonReturn) return;
    }
    [_profiles update:@{@"Host":ip}];
    // A reconnect never requests an EDID change, new RGB lease or pairing.
    NSString *mode=resume ? @"auto" : self.resolution;
    unsigned mbps=RNRecoveryRate(&_network,RNMbps(_bitrate.selectedTag),resume && _qualityMenu.state);
    _requestMbps=mbps;
    RNChroma choice=RNChromaPref(_detail.selectedTag);
    if (resume && RNRGB(choice)) {
        choice=RNChromaAuto;
        [_detail selectItemWithTag:choice];
        _fallback=YES;
        [self updateMode];
    }
    BOOL rgb=RNRGB(choice);
    if (rgb && !approved && ![self confirmSwitch:choice]) return;
    if (rgb) mode=choice==RNWide444 ? @"2304x1440" : @"1920x1080";
    BOOL color=![mode isEqual:@"3440x1440"] && RNChromaForSize(RNSize(mode),choice)==RNAdaptive422;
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
    [self applyImage];
    v.pointerScreen=_screen;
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
    _start.title=resume ? @"Отменить" : @"Подключение…";
    if (resume) _start.enabled=YES;
    setAdaptive(choice!=RNBase);
    _status.stringValue=rgb ? @"Переключаю HDMI на RGB888 · до 90 секунд…" : @"Проверяю RM10 HDMI";
    if (pin) _status.stringValue=[NSString stringWithFormat:@"Введите PIN %@ на экране RM10 и нажмите OK.",pin];
    atomic_store(&stopping,false);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            BOOL ready=c.paired || [c pair:pin];
            if (pin) dispatch_async(dispatch_get_main_queue(),^{
                self->_status.stringValue=ready ? @"Сопряжение сохранено" : @"Сопряжение не удалось";
            });
            RNBoard *board=nil;
            BOOL startedRGB=NO,waitingForBoard=NO;
            // The original session may have disappeared while HDMI was
            // switching back. Poll only, never acquire a new RGB lease.
            if (ready && requireDVBM && !atomic_load(&stopping)) {
                ready=[c check] && !c.occupied;
                if (ready) {
                    board=[[RNBoard alloc] initWithHost:ip control:c];
                    ready=[board dvbmReady];
                    waitingForBoard=!ready;
                }
            }
            if (ready && rgb && !atomic_load(&stopping)) {
                board=[[RNBoard alloc] initWithHost:ip control:c];
                ready=[c check] && !c.occupied && [board beginRGBWide:choice==RNWide444];
                startedRGB=ready;
            } else if (ready && ![mode isEqual:@"auto"] && !atomic_load(&stopping)) {
                board=[[RNBoard alloc] initWithHost:ip control:c];
                ready=[c check] && [board prepare:mode color:color confirm:^BOOL(NSString *from,NSString *to,BOOL useColor) {
                    __block BOOL ok=NO;
                    dispatch_sync(dispatch_get_main_queue(),^{
                        if (atomic_load(&stopping)) return;
                        NSAlert *alert=[NSAlert new];
                        if ([from isEqual:to]) {
                            alert.messageText=@"Включить Adaptive 4:2:2 на RM10?";
                            alert.informativeText=@"RM10 сохранит настройку цвета для всех клиентов. Разрешение HDMI останется прежним.";
                        } else {
                            alert.messageText=[NSString stringWithFormat:@"Сменить HDMI с %@ на %@?",RNSizeTitle(RNSize(from)),RNSizeTitle(RNSize(to))];
                            alert.informativeText=[NSString stringWithFormat:
                                @"RM10 (%@) сохранит новый режим для всех клиентов. Экран ненадолго погаснет. Возможно, понадобится переподключить VDI. %@",ip,
                                useColor ? @"Будет запрошен Adaptive 4:2:2." : @"Дополнительный слой 4:2:2 будет выключен на RM10."];
                        }
                        [alert addButtonWithTitle:@"Отмена"];
                        [alert addButtonWithTitle:@"Сменить и подключиться"];
                        ok=[alert runModal]==NSAlertSecondButtonReturn;
                        if (ok) self->_status.stringValue=@"Переключаю HDMI и проверяю сигнал…";
                    });
                    return ok;
                }];
            }
            NSDictionary *cfg=ready && !atomic_load(&stopping) ? [c launchMode:mode mbps:mbps] : nil;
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
                self->_awaitDVBM=NO;
                self->_rgbSession=startedRGB;
                for (int i=0;i<4;i++) self->_pipeline[i].stringValue=@"—";
                if (!resume) [self->_history reset];
                self->_control=c;
                __weak Control *ctl=c;
                self->_rate=[[RNRate alloc] initWithIP:ip transport:^RNRateReply(uint64_t nonce,unsigned target,unsigned version,unsigned level,int rtt,unsigned jitter,unsigned gaps,unsigned frames,BOOL *fallbackSSH){
                    Control *strong=ctl;
                    if (!strong.paired) { if (fallbackSSH) *fallbackSSH=YES; return (RNRateReply){0}; }
                    NSInteger code=0;
                    NSDictionary *reply=[strong rateWithNonce:nonce kbps:target level:level rtt:rtt jitter:jitter gaps:gaps frames:frames httpStatus:&code];
                    if (code==404) { if (fallbackSSH) *fallbackSSH=YES; return (RNRateReply){0}; }
                    return RNRateReplyFromJSON(reply,nonce,target,level);
                }];
                self->_inSession=self->_transportReady=YES;
                [self updateStatusIcon];
                self->_window.title=@"Prizma   ·   RM10 HDMI   ·   Панель сеанса ⌘I";
                self->_hudSource.stringValue=@"RM10 HDMI";
                self->_hudColor.stringValue=@"H.265";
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
                if (resume) {
                    self->_screen.forwarding=NO;
                    self->_window.title=@"Prizma   ·   Связь восстановлена   ·   ⌘K для включения ввода";
                } else [self input:nil];
                if (!resume) [self placeSession];
                if (!self->_transitioning && !self->_movingDisplay && self->_fullscreen.state==NSControlStateValueOn &&
                    !(self->_window.styleMask & NSWindowStyleMaskFullScreen)) {
                    self->_enteredForSession=YES;
                    [self->_window toggleFullScreen:nil];
                }
            },^{ self->_transportReady=NO; self->_screen.forwarding=NO; self->_control=nil; }) : 21;
            // /cancel on this server is global. After loss of ownership the
            // server expires the transport; never cancel a later viewer.
            __block BOOL interrupted=NO;
            dispatch_sync(dispatch_get_main_queue(),^{ interrupted=self->_wakeDisconnect || !self->_cancelled; });
            if (RNCanClose(cfg!=nil,online,interrupted,rc)) [c close];
            if (startedRGB) {
                dispatch_sync(dispatch_get_main_queue(),^{
                    self->_inSession=NO;
                    self->_status.stringValue=@"Жду возврата 2304 × 1440 и DVBM…";
                    [self layout];
                });
            }
            BOOL restored=!startedRGB || [board waitForDVBM];
            dispatch_async(dispatch_get_main_queue(),^{
                if (!restored) { self->_reconnect=NO; self->_awaitDVBM=YES; }
                BOOL lost=online || (resume && (waitingForBoard || c.transientFailure || rc==22));
                if (lost && !c.occupied && [self queueRecovery]) return;
                [self finish:board.problem ?: c.problem ?: (c.occupied ? @"RM10 занят другим сеансом" :
                    rc ? @"Ошибка запуска или потеря соединения" : @"Сеанс завершён")];
            });
        }
    });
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
    if (_transportReady) [_window makeFirstResponder:_screen];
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
    _menuHUD=[session addItemWithTitle:@"Панель сеанса" action:@selector(panel:) keyEquivalent:@"i"];
    _menuHUD.target=self;
    _menuInput=[session addItemWithTitle:@"Передавать клавиатуру и мышь" action:@selector(input:) keyEquivalent:@"k"];
    _menuInput.target=self;
    _menuMode=[session addItemWithTitle:@"Адаптивный цвет" action:@selector(toggle:) keyEquivalent:@"9"];
    _menuMode.target=self;
    for (NSArray *option in @[@[@"Reconnect",@"Восстанавливать соединение"],@[@"AutoQuality",@"Автокачество при нагрузке"],@[@"LocalCursor",@"Локальный курсор"],@[@"HDMIAudio",@"Звук HDMI при подключении"]]) {
        NSMenuItem *item=[session addItemWithTitle:option[1] action:@selector(sessionPreference:) keyEquivalent:@""];
        item.target=self;
        item.representedObject=option[0];
        if ([option[0] isEqual:@"Reconnect"]) _recoveryMenu=item;
        else if ([option[0] isEqual:@"AutoQuality"]) _qualityMenu=item;
        else if ([option[0] isEqual:@"HDMIAudio"]) _audioMenu=item;
        else {
            _cursorMenu=item;
            item.toolTip=@"Подменять распознанную стрелку, текстовый курсор и перекрестие. Остальные формы остаются в видео. Если выключить, виден только указатель HDMI.";
        }
    }
    _rateMenu=[session addItemWithTitle:@"Адаптивный битрейт DVBM" action:@selector(sessionPreference:) keyEquivalent:@""];
    _rateMenu.target=self; _rateMenu.representedObject=@"AdaptiveBitrate";
    _rateMenu.toolTip=@"При перегрузке снижает битрейт. С обновлённым DVBM временно отключает дополнительный цвет и уменьшает ключевые кадры. Требуется SSH.";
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
    _screen.videoSize=RNSize(@"auto");
    _screen.layer=[CAMetalLayer layer]; _screen.wantsLayer=YES;
    _home=[NSView new]; _bar=[NSView new];
    _sidebar=[[RNConnectionSidebar alloc] initWithFrame:NSMakeRect(0,0,272,648)];
    _sidebar.action=^(RNConnectionAction action,PRConnection *item) { [inputOwner connectionAction:action item:item]; };
    [_sidebar reload:_profiles.connections];
    for (NSView *v in @[_screen,_sidebar,_home,_bar]) [_window.contentView addSubview:v];
    _home.frame=NSMakeRect(0,0,600,512);
    NSImageView *logo=[NSImageView imageViewWithImage:NSApp.applicationIconImage];
    logo.imageScaling=NSImageScaleProportionallyUpOrDown;
    logo.frame=NSMakeRect(-3,442,68,68);
    [_home addSubview:logo];
    _heading=fieldLabel(_home,@"Prizma",NSMakeRect(74,470,360,32),25,YES);
    _heading.maximumNumberOfLines=1;
    _heading.lineBreakMode=NSLineBreakByTruncatingTail;
    _subtitle=fieldLabel(_home,@"",NSMakeRect(75,449,366,20),13,NO);
    _subtitle.maximumNumberOfLines=1;
    _subtitle.lineBreakMode=NSLineBreakByTruncatingTail;
    _verify=[NSButton buttonWithTitle:@"Проверить" image:[NSImage imageWithSystemSymbolName:@"antenna.radiowaves.left.and.right" accessibilityDescription:nil] target:self action:@selector(verify:)];
    _verify.frame=NSMakeRect(449,455,150,34);
    _verify.toolTip=@"Проверить сопряжение и доступность RM10 без запуска видео";
    [_home addSubview:_verify];
    _automatic=[NSButton checkboxWithTitle:@"Авто" target:self action:@selector(toggleAutomatic:)];
    _automatic.frame=NSMakeRect(6,403,78,28);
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
    [_profilePicker setToolTip:@"⌥⌘3 · Дисплей можно выбрать внизу окна. HDMI меняется только при подключении." forSegment:RNExternal];
    _profilePicker.frame=NSMakeRect(87,400,509,34);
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
    _host.frame=NSMakeRect(4,354,251,31);
    _host.target=self; _host.action=@selector(connect:);
    [(NSTextFieldCell *)_host.cell setSendsActionOnEndEditing:NO];
    [_home addSubview:_host];
    _favorite=symbolButton(_home,self,@selector(changeConnection:),@"star",@"В избранное",NSMakeRect(275,350,42,38));
    _editConnection=symbolButton(_home,self,@selector(changeConnection:),@"square.and.pencil",@"Изменить подключение",NSMakeRect(320,350,42,38));
    _favorite.symbolConfiguration=_editConnection.symbolConfiguration=
        [NSImageSymbolConfiguration configurationWithPointSize:18 weight:NSFontWeightMedium];
    _saveConnection=[NSButton buttonWithTitle:@"Сохранить…" target:self action:@selector(addConnection:)];
    _saveConnection.frame=NSMakeRect(263,352,108,34);
    [_home addSubview:_saveConnection];
    _start=[NSButton buttonWithTitle:@"Подключиться" target:self action:@selector(connect:)];
    _start.controlSize=NSControlSizeLarge;
    _start.bezelColor=NSColor.controlAccentColor;
    _start.keyEquivalent=@"\r";
    _start.frame=NSMakeRect(378,349,222,44);
    [_home addSubview:_start];
    NSBox *group=[NSBox new];
    group.boxType=NSBoxCustom;
    group.titlePosition=NSNoTitle;
    group.borderWidth=1;
    group.cornerRadius=14;
    group.fillColor=NSColor.controlBackgroundColor;
    group.borderColor=NSColor.separatorColor;
    group.contentViewMargins=NSZeroSize;
    group.frame=NSMakeRect(4,116,592,221);
    [_home addSubview:group];
    NSView *body=group.contentView;
    _preset=[self popup:body label:@"Качество" y:172 titles:@[@"Своё",@"Максимум",@"Баланс",@"Экономия"] tags:@[@0,@1,@2,@3]];
    [_preset itemAtIndex:0].enabled=NO;
    _preset.autoenablesItems=NO;
    _preset.toolTip=@"Максимум — 60 FPS и 60 Мбит/с. Баланс — 60 и 30. Экономия — 30 и 10. HDMI не меняется.";
    NSMutableArray *modes=[NSMutableArray arrayWithObject:@"Авто · текущий сигнал"];
    for (NSString *token in RNResolutions()) {
        CGSize size=RNSize(token);
        [modes addObject:[NSString stringWithFormat:@"%@   ·   %@",RNSizeTitle(size),
            size.width==3440 ? @"40 Гц" : (int)size.width*10==(int)size.height*16 ? @"16:10" : @"16:9"]];
    }
    [modes addObject:@"По дисплею"];
    _resolution=[self popup:body label:@"Разрешение HDMI" y:133 titles:modes tags:@[@0,@1,@2,@3,@4,@5,@6]];
    _fps=[self popup:body label:@"Показ на Mac" y:94 titles:@[@"60 FPS",@"30 FPS",@"20 FPS",@"15 FPS"] tags:@[@60,@30,@20,@15]];
    _fps.toolTip=@"Лимит показа на Mac. Сервер передаёт поток с частотой до 60 FPS.";
    _bitrate=[self popup:body label:@"Битрейт H.265" y:55 titles:@[@"60 Мбит/с",@"50 Мбит/с",@"40 Мбит/с",@"30 Мбит/с",@"20 Мбит/с",@"10 Мбит/с"] tags:@[@60,@50,@40,@30,@20,@10]];
    _bitrate.toolTip=@"Запрос к серверу при подключении. Фактический поток зависит от изображения и ограничений RM10.";
    _detail=[self popup:body label:@"Режим цвета" y:16
        titles:@[@"Авто · по потоку",@"4:2:0 · базовый",@"Adaptive 4:2:2",@"4:4:4 · 1080p RGB",@"4:4:4 · 1440p RGB"]
        tags:@[@0,@420,@422,@444,@445]];
    _detail.autoenablesItems=NO;
    _detail.toolTip=@"Между 4:2:2 и 4:4:4 приложение переподключается. Авто и 4:2:0 меняют обработку только на Mac.";
    for (int i=0;i<4;i++) {
        NSBox *rule=[NSBox new]; rule.boxType=NSBoxSeparator;
        rule.frame=NSMakeRect(18,51+39*i,554,1);
        [body addSubview:rule];
    }
    _hint=fieldLabel(_home,@"",NSMakeRect(7,74,587,36),13,NO);
    _viewOnly=[NSButton checkboxWithTitle:@"Только просмотр" target:self action:@selector(input:)];
    _fullscreen=[NSButton checkboxWithTitle:@"На весь экран" target:self action:@selector(optionsChanged:)];
    _audio=[NSButton checkboxWithTitle:@"Звук HDMI" target:self action:@selector(audioChanged:)];
    _audio.toolTip=@"Воспроизводить звук HDMI этого подключения на Mac";
    _viewOnly.frame=NSMakeRect(6,44,154,27);
    _audio.frame=NSMakeRect(165,44,105,27);
    _fullscreen.frame=NSMakeRect(467,44,130,27);
    _displayButton=[NSButton buttonWithTitle:@"Текущий дисплей"
        image:[NSImage imageWithSystemSymbolName:@"display" accessibilityDescription:nil]
        target:self action:@selector(showDisplayMenu:)];
    _displayButton.frame=NSMakeRect(267,40,190,33);
    _displayButton.accessibilityLabel=@"Дисплей для сеанса";
    _displayButton.cell.lineBreakMode=NSLineBreakByTruncatingTail;
    for (NSButton *b in @[_viewOnly,_audio,_displayButton,_fullscreen]) [_home addSubview:b];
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
    NSButton *stop=[NSButton buttonWithTitle:@"Отключиться" target:self action:@selector(disconnect:)];
    _adaptive.frame=NSMakeRect(446,11,127,26);
    _input.frame=NSMakeRect(576,11,63,26);
    stop.frame=NSMakeRect(641,7,133,34);
    for (NSView *b in @[_liveFPS,_adaptive,_input,stop]) { b.autoresizingMask=NSViewMinXMargin; [_bar addSubview:b]; }
    [self buildPanel];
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
        if ([NSBundle.mainBundle.bundleIdentifier isEqual:@"local.mindw0rk.Prizma"]) importLegacySettings();
        if (argc==2 && !strcmp(argv[1],"--check")) {
            RNProfiles *profiles=[[RNProfiles alloc] initWithDefaults:NSUserDefaults.standardUserDefaults];
            Control *c=[[Control alloc] initWithHost:[profiles stringForKey:@"Host"]];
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
