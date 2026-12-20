// SPDX-License-Identifier: GPL-3.0-or-later
#import "Session.h"
#import "RemoteInput.h"
#import "KeyDeck.h"
#import "DisplayColor.h"
#import "Rate.h"
#include "SessionPolicy.h"
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#import <Metal/Metal.h>

@interface Canvas : UIView
@property(nonatomic,strong,readonly) CAMetalLayer *surface;
@property(nonatomic,strong,readonly) UIView *desktop;
@property(nonatomic) CGSize pixels;
@property(nonatomic) PRViewport viewport;
@property(nonatomic) unsigned scaleMode;
@end
@implementation Canvas {
    NSTimer *_settle;
    CGSize _desired;
    BOOL _pinching;
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    self.clipsToBounds=YES;
    _viewport=PRFit();
    _desktop=[UIView new];
    [self addSubview:_desktop];
    _surface=[CAMetalLayer layer];
    RNApplySourceColor(_surface,RNDesktopSDR);
    [_desktop.layer addSublayer:_surface];
    [self registerForTraitChanges:@[UITraitDisplayScale.class] withAction:@selector(setNeedsLayout)];
    return self;
}
- (void)setPixels:(CGSize)size {
    if (CGSizeEqualToSize(size,_pixels)) return;
    [_settle invalidate]; _settle=nil;
    _pinching=NO;
    _pixels=size;
    [self setNeedsLayout];
}
- (void)setViewport:(PRViewport)viewport {
    _pinching=viewport.scale>1 && _viewport.scale!=viewport.scale;
    _viewport=viewport;
    [self setNeedsLayout];
}
- (void)setScaleMode:(unsigned)mode {
    _scaleMode=mode;
    _pinching=NO;
    [_settle invalidate]; _settle=nil;
    [self setNeedsLayout];
}
- (void)updateTarget:(CGSize)size {
    if (CGSizeEqualToSize(_desired,size) && _settle && _pinching) return;
    _desired=size;
    [_settle invalidate]; _settle=nil;
    if (CGSizeEqualToSize(_surface.drawableSize,size)) return;
    if (!_pinching) { _surface.drawableSize=size; return; }
    // Follow fingers immediately with the view transform. Reconfigure
    // MetalFX once after a zoom settles, never once per touch sample.
    __weak Canvas *weak=self;
    _settle=[NSTimer scheduledTimerWithTimeInterval:.18 repeats:NO block:^(NSTimer *timer){
        Canvas *c=weak;
        if (!c || timer!=c->_settle) return;
        c->_settle=nil;
        c->_pinching=NO;
        [c setNeedsLayout];
    }];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_pixels.width || !_pixels.height || CGRectIsEmpty(self.bounds)) return;
    // Keep the image and input transform independent of the GPU output grid.
    CGSize area=self.bounds.size,base=PRFitSize(area,_pixels);
    CGRect visible=PRFrame(_viewport,area,_pixels);
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _desktop.bounds=(CGRect){CGPointZero,base};
    _desktop.center=CGPointMake(CGRectGetMidX(visible),CGRectGetMidY(visible));
    _desktop.transform=CGAffineTransformMakeScale(_viewport.scale,_viewport.scale);
    _surface.frame=_desktop.bounds;
    if (!_surface.hidden) {
        CGSize output=RNOutputSize(_pixels,visible.size,self.traitCollection.displayScale,_scaleMode);
        [self updateTarget:output];
    }
    [CATransaction commit];
}
@end

@interface Session ()
- (void)route;
- (void)monitorDidDisconnect;
@end

// Limelight has one connection per process. An external scene is a view
// destination, never a second network client or a second decoder.
static __weak Session *active;
static __weak UIView *monitor;

@implementation MonitorScene
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
    if (![scene.session.role isEqual:UIWindowSceneSessionRoleExternalDisplayNonInteractive]) return;
    self.window=[[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    UIViewController *root=[UIViewController new];
    root.view.backgroundColor=UIColor.blackColor;
    self.window.rootViewController=root;
    self.window.hidden=NO;
    monitor=root.view;
    [active route];
}
- (void)sceneDidDisconnect:(UIScene *)scene {
    if (monitor==self.window.rootViewController.view) {
        monitor=nil;
        [active monitorDidDisconnect];
    }
    self.window=nil;
}
@end

@implementation Session {
    NSString *_host,*_mode;
    unsigned _rate,_fps;
    RNChroma _color;
    BOOL _audio,_started,_online,_focused,_ending,_keepAwake;
    BOOL _test,_preferLocal,_trackpad;
    unsigned _scaleMode;
    NSString *_output,*_latencyNote;
    CGSize _renderedInput;
    UIButton *_options,*_keysButton,*_zoomButton;
    PRKeyDeck *_deck;
    PRViewport _startView;
    UILabel *_hardware,*_results,*_capabilities;
    UIImageView *_marker;
    PRProbe _probe;
    UIView *_pad;
    Canvas *_canvas;
    RemoteInput *_input;
    UILabel *_hint,*_status;
    UIButton *_exit,*_toggle;
    Video *_video;
    Control *_control;
    RNRate *_rateControl;
    NSTimer *_rateTimer;
    BOOL _autoRate;
    id _accessory;
    UIBackgroundTaskIdentifier _background;
}
+ (BOOL)busy { return active!=nil; }
- (instancetype)initForHardwareCheck {
    if (active || !(self=[super init])) return nil;
    _test=YES;
    _background=UIBackgroundTaskInvalid;
    self.modalPresentationStyle=UIModalPresentationFullScreen;
    return self;
}
- (instancetype)initWithHost:(NSString *)ip mode:(NSString *)mode rate:(unsigned)rate fps:(unsigned)fps color:(RNChroma)color audio:(BOOL)audio {
    if (active || !(self=[super init])) return nil;
    _host=[ip copy]; _mode=[mode copy]; _rate=rate; _fps=fps; _color=color; _audio=audio;
    _background=UIBackgroundTaskInvalid;
    self.modalPresentationStyle=UIModalPresentationFullScreen;
    return self;
}
static UILabel *label(UIFontTextStyle style) {
    UILabel *label=[UILabel new];
    label.numberOfLines=0;
    label.textColor=UIColor.labelColor;
    label.textAlignment=NSTextAlignmentCenter;
    label.font=[UIFont preferredFontForTextStyle:style];
    label.adjustsFontForContentSizeCategory=YES;
    return label;
}
- (UIButton *)button:(NSString *)name action:(SEL)action {
    UIButton *b=[UIButton buttonWithType:UIButtonTypeSystem];
    UIButtonConfiguration *cfg=UIButtonConfiguration.grayButtonConfiguration;
    cfg.contentInsets=NSDirectionalEdgeInsetsMake(4,4,4,4);
    b.configuration=cfg;
    [b setTitle:name forState:UIControlStateNormal];
    if (action) [b addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    b.titleLabel.numberOfLines=0;
    b.titleLabel.textAlignment=NSTextAlignmentCenter;
    return b;
}
- (UIButton *)icon:(NSString *)symbol name:(NSString *)name action:(SEL)action {
    UIButton *b=[self button:nil action:action];
    b.accessibilityLabel=name;
    [b setImage:[UIImage systemImageNamed:symbol] forState:UIControlStateNormal];
    return b;
}
- (void)placeMarker {
    CGSize area=_canvas.desktop.bounds.size;
    _marker.center=CGPointMake(_probe.x*area.width,_probe.y*area.height);
}
- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    CGRect safe=self.view.safeAreaLayoutGuide.layoutFrame;
    if (CGRectIsEmpty(safe)) return;
    PRWorkspace layout=PRWorkspaceFor(safe,!_deck.hidden);
    _pad.frame=layout.pad;
    if (!_deck.hidden) _deck.frame=layout.keys;
    CGFloat width=layout.bar.size.width;
    BOOL compact=width<386 ||
        UIContentSizeCategoryIsAccessibilityCategory(self.traitCollection.preferredContentSizeCategory);
    _status.hidden=layout.bar.size.height<66;
    _status.frame=CGRectMake(layout.bar.origin.x+4,layout.bar.origin.y,width-8,20);

    CGFloat x=layout.bar.origin.x+2,y=CGRectGetMaxY(layout.bar)-45;
    NSArray *items=@[_toggle,_keysButton,_zoomButton,_options,_exit];
    CGFloat gap=width<320?3:6;
    NSUInteger n=items.count-_zoomButton.hidden;
    CGFloat small=width<320?44:48;
    CGFloat extra=width<320?4:14;
    CGFloat primary=width-4-(n-1)*(small+gap)-(_zoomButton.hidden?0:extra);
    [self updateToggle:compact iconOnly:primary<92];
    for (UIButton *b in items) {
        if (b.hidden) continue;
        CGFloat w=b==_toggle?primary:b==_zoomButton?small+extra:small;
        b.frame=CGRectMake(x,y,w,44);
        x+=w+gap;
    }
    if (_test) {
        [_canvas layoutIfNeeded];
        CGFloat height=_canvas.desktop.bounds.size.height;
        _hardware.hidden=height<145;
        _capabilities.hidden=height<175;
        [self placeMarker];
    }
}
- (void)updateToggle:(BOOL)compact iconOnly:(BOOL)iconOnly {
    NSString *name=_input.enabled?@"Отключить ввод":@"Включить ввод";
    NSString *title=compact?(_input.enabled?@"Ввод вкл.":@"Ввод выкл."):name;
    if (iconOnly) title=@"";
    if (![_toggle.currentTitle isEqualToString:title]) [_toggle setTitle:title forState:UIControlStateNormal];
    UIImage *image=iconOnly?[UIImage systemImageNamed:_input.enabled?@"hand.raised.fill":@"hand.tap"]:nil;
    if (_toggle.currentImage!=image) [_toggle setImage:image forState:UIControlStateNormal];
    _toggle.accessibilityLabel=name;
}
- (void)applyZoom:(PRViewport)view {
    _canvas.viewport=view;
    _input.magnified=view.scale>1;
    NSString *title=view.scale==1?@"1×":[NSString stringWithFormat:@"%.1f×",view.scale];
    if (![_zoomButton.currentTitle isEqualToString:title]) [_zoomButton setTitle:title forState:UIControlStateNormal];
    _zoomButton.accessibilityLabel=_input.magnified?@"Показать весь экран":@"Увеличить вдвое";
    _zoomButton.accessibilityValue=title;
    _zoomButton.accessibilityHint=@"Разведите пальцы на видео для плавного увеличения";
}
- (void)toggleZoom {
    if (_canvas.superview!=_pad) return;
    [self applyZoom:_input.magnified?PRFit():(PRViewport){2,{.5,.5}}];
}
- (void)transform:(BOOL)begin anchor:(CGPoint)a centre:(CGPoint)c factor:(CGFloat)factor {
    if (_canvas.superview!=_pad || !_focused || _ending) return;
    if (begin) _startView=_canvas.viewport;
    [self applyZoom:PRTransform(_startView,_pad.bounds.size,_canvas.pixels,a,c,factor)];
}
- (void)setTyping:(BOOL)show {
    show=show && _input.enabled && _focused && !_ending;
    if (show==(!_deck.hidden)) return;
    [_deck reset];
    _deck.hidden=!show;
    [_keysButton setImage:[UIImage systemImageNamed:show?@"keyboard.chevron.compact.down":@"keyboard"]
                 forState:UIControlStateNormal];
    _keysButton.accessibilityLabel=show?@"Скрыть клавиатуру":@"Показать клавиатуру";
    [self.view setNeedsLayout];
}
- (void)toggleKeys { [self setTyping:_deck.hidden]; }
- (void)showProbe:(PRProbe)p {
    BOOL change=!_results.text.length || p.keys!=_probe.keys || p.modifiers!=_probe.modifiers ||
        p.scrolls!=_probe.scrolls || memcmp(p.clicks,_probe.clicks,sizeof(p.clicks));
    _probe=p;
    [self placeMarker];
    if (change) _results.text=[NSString stringWithFormat:
        @"Нажатия клавиш · %u%@%@%@\nЛевая · %u    Средняя · %u    Правая · %u\nПрокрутка · %u",p.keys,
        (p.modifiers&1)?@"   Shift":@"",(p.modifiers&2)?@"   Ctrl":@"",(p.modifiers&4)?@"   Alt":@"",
        p.clicks[1],p.clicks[2],p.clicks[3],p.scrolls];
}
- (void)makeCheck {
    _canvas.pixels=CGSizeMake(2304,1440);
    _canvas.surface.hidden=YES;
    UIView *desktop=_canvas.desktop;
    desktop.backgroundColor=UIColor.secondarySystemBackgroundColor;
    desktop.layer.cornerRadius=12;
    desktop.clipsToBounds=YES;
    _hardware=label(UIFontTextStyleCallout);
    _results=label(UIFontTextStyleBody);
    _capabilities=label(UIFontTextStyleFootnote);
    _capabilities.textColor=UIColor.secondaryLabelColor;
    id<MTLDevice> gpu=MTLCreateSystemDefaultDevice();
    id<MTLLibrary> lib=[gpu newDefaultLibrary];
    BOOL ready=[lib newFunctionWithName:@"convert709"] && [lib newFunctionWithName:@"composite422"];
    _capabilities.text=[NSString stringWithFormat:@"Metal · %@    HEVC · %@",
        ready?@"есть":@"недоступен",
        VTIsHardwareDecodeSupported(kCMVideoCodecType_HEVC)?@"аппаратный":@"нет аппаратного"];
    __weak UILabel *details=_capabilities;
    [Video checkSpatial:^(BOOL ok){
        UILabel *line=details;
        if (line) line.text=[line.text stringByAppendingString:ok?@"    MetalFX 4K ✓":@"    MetalFX 4K недоступен"];
    }];
    UIStackView *info=[[UIStackView alloc] initWithArrangedSubviews:@[_hardware,_results,_capabilities]];
    info.axis=UILayoutConstraintAxisVertical;
    info.spacing=12;
    info.translatesAutoresizingMaskIntoConstraints=NO;
    [desktop addSubview:info];
    [NSLayoutConstraint activateConstraints:@[
        [info.centerYAnchor constraintEqualToAnchor:desktop.centerYAnchor],
        [info.leadingAnchor constraintEqualToAnchor:desktop.leadingAnchor constant:12],
        [info.trailingAnchor constraintEqualToAnchor:desktop.trailingAnchor constant:-12]
    ]];
    _marker=[[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"scope"]];
    _marker.bounds=CGRectMake(0,0,24,24);
    _marker.tintColor=UIColor.systemYellowColor;
    _marker.contentMode=UIViewContentModeScaleAspectFit;
    [desktop addSubview:_marker];
    [self showProbe:(PRProbe){.x=.5,.y=.5}];
    __weak Session *weak=self;
    _input.onProbe=^(PRProbe p){ [weak showProbe:p]; };
    __weak UILabel *hardware=_hardware;
    _input.onHardware=^(BOOL keys,BOOL mouse){
        hardware.text=[NSString stringWithFormat:@"Клавиатура · %@\nМышь · %@",
            keys?@"подключена":@"не обнаружена",mouse?@"подключена":@"не обнаружена"];
    };
    [_input reportHardware];
}
- (void)viewDidLoad {
    [super viewDidLoad];
    self.overrideUserInterfaceStyle=UIUserInterfaceStyleDark;
    self.view.backgroundColor=UIColor.blackColor;
    _canvas=[[Canvas alloc] initWithFrame:CGRectZero];
    _trackpad=[NSUserDefaults.standardUserDefaults boolForKey:@"PrizmaTrackpad"];
    NSNumber *autoRate=[NSUserDefaults.standardUserDefaults objectForKey:@"PrizmaAutoRate"];
    _autoRate=autoRate ? autoRate.boolValue : YES;
    NSNumber *saved=[NSUserDefaults.standardUserDefaults objectForKey:@"PrizmaScaleMode"];
    _scaleMode=saved && (saved.intValue==RNFitSource || saved.intValue==RNUltraHD)?
        saved.unsignedIntValue:RNRetinaAuto;
#if TARGET_OS_SIMULATOR
    _scaleMode=RNFitSource;
#endif
    _canvas.userInteractionEnabled=NO;
    _canvas.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;
    _pad=[UIView new];
    _pad.clipsToBounds=YES;
    _input=[[RemoteInput alloc] initWithPad:_pad localTest:_test];
    __weak Session *weak=self;
    _input.targetAt=^PRPointerTarget(CGPoint p,BOOL dragging) {
        Session *s=weak;
        if (!s || s->_ending || !s->_focused || !s->_online || s->_canvas.hidden ||
            s->_canvas.superview!=s->_pad || s->_trackpad) return (PRPointerTarget){0};
        Canvas *c=s->_canvas;
        if (!s->_test && !CGSizeEqualToSize(c.pixels,s->_renderedInput)) return (PRPointerTarget){0};
        return PRMapPoint(c.viewport,c.bounds.size,c.pixels,p,dragging);
    };
    _input.onTransform=^(BOOL begin,CGPoint a,CGPoint c,CGFloat f) {
        [weak transform:begin anchor:a centre:c factor:f];
    };
    if (_test) [self makeCheck];
    _hint=label(UIFontTextStyleBody);
    _hint.translatesAutoresizingMaskIntoConstraints=NO;
    [_pad addSubview:_hint];
    [self.view addSubview:_pad];
    _toggle=[self button:@"Включить ввод" action:@selector(toggle)];
    _toggle.enabled=NO;
    _toggle.titleLabel.numberOfLines=1;
    _toggle.titleLabel.adjustsFontSizeToFitWidth=YES;
    _exit=[self icon:@"xmark" name:@"Завершить" action:@selector(stop)];
    _exit.tintColor=UIColor.systemRedColor;
    _status=label(UIFontTextStyleCaption1);
    _status.text=_test?@"Проверка без подключения":@"Подключение к RM10…";
    _status.numberOfLines=1;
    _status.adjustsFontSizeToFitWidth=YES;
    _status.minimumScaleFactor=.8;
    _options=[self icon:@"slider.horizontal.3" name:@"Касания, масштаб и экран" action:NULL];
    _options.showsMenuAsPrimaryAction=YES;
    _keysButton=[self icon:@"keyboard" name:@"Показать клавиатуру" action:@selector(toggleKeys)];
    _keysButton.enabled=NO;
    _zoomButton=[self button:@"1×" action:@selector(toggleZoom)];
    _zoomButton.titleLabel.numberOfLines=1;
    _zoomButton.titleLabel.adjustsFontSizeToFitWidth=YES;
    [self applyZoom:PRFit()];
    _deck=[[PRKeyDeck alloc] initWithFrame:CGRectZero];
    _deck.hidden=YES;
    _deck.sendStroke=^BOOL(PRStroke stroke) {
        Session *s=weak;
        if (!s || !s->_online || !s->_focused || s->_ending || s->_deck.hidden) return NO;
        return [s->_input stroke:stroke];
    };
    for (UIView *v in @[_status,_options,_keysButton,_zoomButton,_toggle,_exit,_deck])
        [self.view addSubview:v];
    [NSLayoutConstraint activateConstraints:@[
        [_hint.centerYAnchor constraintEqualToAnchor:_pad.centerYAnchor],
        [_hint.leadingAnchor constraintEqualToAnchor:_pad.leadingAnchor constant:12],
        [_hint.trailingAnchor constraintEqualToAnchor:_pad.trailingAnchor constant:-12]
    ]];
    [self.view setNeedsLayout];
}
- (BOOL)prefersPointerLocked { return _input.enabled; }
- (void)enable:(BOOL)value {
    _input.enabled=value && _online && _focused && !_ending;
    if (!_input.enabled) [self setTyping:NO];
    _keysButton.enabled=_input.enabled;
    [self setNeedsUpdateOfPrefersPointerLocked];
    [self route];
}
- (void)toggle { [self enable:!_input.enabled]; }
- (void)refreshStatus {
    if (!_online || _ending) return;
    NSString *kind=!_input.enabled?@"Просмотр":_input.directTouch?@"Касание":@"Трекпад";
    NSString *target=_canvas.superview==_pad?@"":@" · Монитор";
    NSString *rateNote=_autoRate && _rateControl.target ? [NSString stringWithFormat:@" · %.0f Мбит/с",_rateControl.target/1000.] : @"";
    NSString *latency=!_test && _latencyNote.length ? _latencyNote : @"";
    _status.text=[NSString stringWithFormat:@"%@ · %@%@%@%@",_test?@"Без сети":_output ?: @"HEVC",kind,target,rateNote,latency];
}
- (void)applyScale {
    _canvas.scaleMode=_scaleMode;
    [_video setImageFlags:RNWantsSpatial(_scaleMode)?RNSpatialFlag:0];
}
- (void)chooseScale:(unsigned)mode {
    if (_ending || _test) return;
    _scaleMode=mode;
    [NSUserDefaults.standardUserDefaults setInteger:mode forKey:@"PrizmaScaleMode"];
    [self applyScale];
    [self rebuildOptions];
}
- (void)chooseTrackpad:(BOOL)value {
    if (_ending || PRUseMonitor(monitor!=nil,_preferLocal)) return;
    _trackpad=value;
    [NSUserDefaults.standardUserDefaults setBool:value forKey:@"PrizmaTrackpad"];
    _input.directTouch=!value;
    [self refreshStatus];
    [self rebuildOptions];
}
- (void)toggleAutoRate {
    _autoRate=!_autoRate;
    [NSUserDefaults.standardUserDefaults setBool:_autoRate forKey:@"PrizmaAutoRate"];
    [self refreshStatus];
    [self rebuildOptions];
}
- (void)rebuildOptions {
    BOOL external=PRUseMonitor(monitor!=nil,_preferLocal);
    __weak Session *weak=self;
    NSMutableArray *groups=[NSMutableArray new];
    if (monitor) {
        UIAction *route=[UIAction actionWithTitle:external?@"Вернуть на устройство":@"Показать на мониторе"
            image:[UIImage systemImageNamed:@"display"] identifier:nil handler:^(UIAction *a){
                [weak switchDestination];
            }];
        [groups addObject:route];
    }
    if (!external) {
        UIAction *touch=[UIAction actionWithTitle:@"Касание" image:[UIImage systemImageNamed:@"hand.tap"]
            identifier:nil handler:^(UIAction *a){ [weak chooseTrackpad:NO]; }];
        touch.subtitle=@"Щелчок под пальцем";
        UIAction *pad=[UIAction actionWithTitle:@"Трекпад" image:[UIImage systemImageNamed:@"cursorarrow"]
            identifier:nil handler:^(UIAction *a){ [weak chooseTrackpad:YES]; }];
        pad.subtitle=@"Щелчок под указателем";
        (_trackpad?pad:touch).state=UIMenuElementStateOn;
        [groups addObject:[UIMenu menuWithTitle:@"Указатель" image:nil identifier:nil
            options:UIMenuOptionsDisplayInline children:@[touch,pad]]];
    }
    if (!_test && !TARGET_OS_SIMULATOR) {
        NSMutableArray *modes=[NSMutableArray new];
        for (NSNumber *key in @[@(RNRetinaAuto),@(RNUltraHD),@(RNFitSource)]) {
            unsigned m=key.unsignedIntValue;
            NSString *name=m==RNRetinaAuto?@"Авто · Retina / 4K":m==RNUltraHD?@"До 4K":@"Без MetalFX";
            UIAction *item=[UIAction actionWithTitle:name image:nil identifier:nil
                handler:^(UIAction *a){ [weak chooseScale:m]; }];
            if (m==RNRetinaAuto) item.subtitle=@"По размеру видео с учётом зума";
            if (m==RNUltraHD) item.subtitle=@"Максимальное качество, выше расход заряда";
            item.state=m==_scaleMode?UIMenuElementStateOn:UIMenuElementStateOff;
            [modes addObject:item];
        }
        [groups addObject:[UIMenu menuWithTitle:@"MetalFX Spatial" image:nil identifier:nil
            options:UIMenuOptionsDisplayInline children:modes]];
        UIAction *adaptiveRate=[UIAction actionWithTitle:@"Автобитрейт DVBM"
            image:[UIImage systemImageNamed:@"speedometer"] identifier:nil handler:^(UIAction *a){ [weak toggleAutoRate]; }];
        adaptiveRate.state=_autoRate?UIMenuElementStateOn:UIMenuElementStateOff;
        [groups addObject:[UIMenu menuWithTitle:@"" image:nil identifier:nil
            options:UIMenuOptionsDisplayInline children:@[adaptiveRate]]];
    }
    _options.menu=[UIMenu menuWithChildren:groups];
    _options.accessibilityValue=_input.directTouch?@"Касание":@"Трекпад";
}
- (void)route {
    BOOL external=PRUseMonitor(monitor!=nil,_preferLocal);
    UIView *destination=external ? monitor : _pad;
    _input.directTouch=!external && !_trackpad;
    [self rebuildOptions];
    _zoomButton.hidden=external;
    [self.view setNeedsLayout];
    if (_canvas.superview!=destination) {
        if (_canvas.superview && _input.enabled) {
            _input.enabled=NO;
            _keysButton.enabled=NO;
            [self setTyping:NO];
            [self setNeedsUpdateOfPrefersPointerLocked];
        }
        [self applyZoom:PRFit()];
        [_canvas removeFromSuperview];
        _canvas.frame=destination.bounds;
        [destination insertSubview:_canvas atIndex:0];
        [_canvas setNeedsLayout];
        if (_test) [self placeMarker];
    }
    _canvas.hidden=!_focused || _ending;
    if (_video) {
        NSInteger maxFPS=external ? 60 : (self.view.window.windowScene.screen.maximumFramesPerSecond ?: UIScreen.mainScreen.maximumFramesPerSecond);
        [_video refreshDisplayHz:maxFPS];
    }
    _hint.hidden=!external;
    _hint.text=_input.enabled ? @"Экран на мониторе\n\nЗдесь трекпад. Один палец двигает курсор, два прокручивают страницу." :
        @"Экран на мониторе\n\nВключите ввод, чтобы использовать этот экран как трекпад.";
    [self refreshStatus];
}
- (void)switchDestination {
    if (!monitor || _ending) return;
    _preferLocal=!_preferLocal;
    [self enable:NO];
}
- (void)monitorDidDisconnect {
    _preferLocal=NO;
    [self enable:NO];
}
- (void)focus:(NSNotification *)note {
    _focused=[note.name isEqual:UISceneDidActivateNotification];
    if (!_focused) [self enable:NO];
    else [self route];
    if ([note.name isEqual:UISceneDidEnterBackgroundNotification] ||
        [note.name isEqual:UISceneDidDisconnectNotification]) [self stop];
}
- (void)audioInterrupted:(NSNotification *)note {
    if (!_audio || _ending || !_online) return;
    NSNumber *kind=note.userInfo[AVAudioSessionInterruptionTypeKey];
    if (kind.unsignedIntegerValue==AVAudioSessionInterruptionTypeEnded)
        RNResumeAudioOutput();
}
- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    if (_started) return;
    _started=YES;
    if (active || _ending) { [self complete:@"Сеанс уже закрыт или занят"]; return; }
    active=self;
    UIWindowScene *scene=self.view.window.windowScene;
    _focused=scene.activationState==UISceneActivationStateForegroundActive;
    for (NSString *name in @[UISceneWillDeactivateNotification,UISceneDidActivateNotification,
                             UISceneDidEnterBackgroundNotification,UISceneDidDisconnectNotification])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(focus:) name:name object:scene];
    if (_audio && !_test)
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(audioInterrupted:)
            name:AVAudioSessionInterruptionNotification object:AVAudioSession.sharedInstance];
#if __IPHONE_OS_VERSION_MAX_ALLOWED >= 270000
    if (@available(iOS 27.0,*)) {
        UISceneConfiguration *config=[[UISceneConfiguration alloc] initWithName:@"MonitorScene"
            sessionRole:UIWindowSceneSessionRoleExternalDisplayNonInteractive];
        config.delegateClass=MonitorScene.class;
        config.sceneClass=UIWindowScene.class;
        _accessory=[self registerSceneAccessory:[UISceneAccessory externalNonInteractiveSceneAccessoryWithConfiguration:config]];
    }
#endif
    [self route];
    if (_test) {
        _online=YES;
        _toggle.enabled=YES;
        [self route];
        return;
    }
    _video=[[Video alloc] initWithLayer:_canvas.surface policy:RNImmediate];
    if (!_video) { [self complete:@"Не удалось запустить Metal"]; return; }
    [self applyScale];
    _canvas.pixels=RNSize(_mode);
    [_canvas layoutIfNeeded];
    __weak Canvas *canvas=_canvas;
    _video.sizeChanged=^(CGSize size){ canvas.pixels=size; };
    __weak Session *weak=self;
    _video.outputChanged=^(CGSize input,CGSize output,BOOL spatial) {
        Session *s=weak;
        if (!s || s->_ending || !CGSizeEqualToSize(input,s->_canvas.pixels)) return;
        s->_renderedInput=input;
        NSString *name=spatial?@"MetalFX":CGSizeEqualToSize(input,output)?@"HEVC":@"Обычное";
        s->_output=[NSString stringWithFormat:@"%@ %.0f×%.0f",name,output.width,output.height];
        [s refreshStatus];
    };
    [_video setDisplayFPS:_fps];
    [_video setChroma:_color];
    setAdaptive(_color!=RNBase);
    atomic_store(&stopping,false);
    _keepAwake=UIApplication.sharedApplication.idleTimerDisabled;
    UIApplication.sharedApplication.idleTimerDisabled=YES;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            Control *c=[[Control alloc] initWithHost:self->_host];
            c.wantsAudio=self->_audio;
            NSDictionary *config=c.paired && !atomic_load(&stopping)?
                [c launchMode:self->_mode mbps:self->_rate]:nil;
            NSString *problem=config?nil:(c.problem ?: @"Проверьте сопряжение с RM10");
            if (config && !atomic_load(&stopping)) {
                __block BOOL started=NO, requestedStop=NO;
                int rc=play(self->_video,config,^{
                    if (self->_ending) return;
                    started=YES;
                    self->_online=YES;
                    if (self.connected) self.connected();
                    self->_toggle.enabled=YES;
                    self->_control=c;
                    __weak Control *ctl=c;
                    self->_rateControl=[[RNRate alloc] initWithIP:self->_host transport:^RNRateReply(uint64_t nonce,unsigned target,unsigned version,unsigned level,int rtt,unsigned jitter,unsigned gaps,unsigned frames,BOOL *fallbackSSH){
                        Control *strong=ctl;
                        if (!strong.paired) return (RNRateReply){0};
                        NSInteger code=0;
                        NSDictionary *reply=[strong rateWithNonce:nonce kbps:target level:level rtt:rtt jitter:jitter gaps:gaps frames:frames httpStatus:&code];
                        (void)fallbackSSH;
                        return code==200 ? RNRateReplyFromJSON(reply,nonce,target,level) : (RNRateReply){0};
                    }];
                    __weak Session *weakSelf=self;
                    dispatch_async(dispatch_get_main_queue(),^{
                        Session *s=weakSelf;
                        if (!s || s->_ending || !s->_online) return;
                        [s->_rateTimer invalidate];
                        s->_rateTimer=[NSTimer scheduledTimerWithTimeInterval:1.0 repeats:YES block:^(NSTimer *timer){
                            Session *cur=weakSelf;
                            if (!cur || !cur->_online || cur->_ending) { [timer invalidate]; return; }
                            unsigned frames=0,gaps=0;
                            uint64_t bytes=0;
                            [cur->_video takeMobileFrames:&frames gaps:&gaps bytes:&bytes];
                            RNBucket b={0};
                            [cur->_video takeBucket:&b];
                            double p50=RNPercentile(&b.stages[RNShown],50);
                            double p95=RNPercentile(&b.stages[RNShown],95);
                            if (p50<0) {
                                p50=RNPercentile(&b.stages[RNClient],50);
                                p95=RNPercentile(&b.stages[RNClient],95);
                            }
                            cur->_latencyNote=p50>=0 ? [NSString stringWithFormat:@" · %.0f/%.0f мс",p50,p95] : nil;
                            uint32_t rtt=0,variance=0;
                            BOOL rttOK=LiGetEstimatedRttInfo(&rtt,&variance);
                            RNTraffic traffic={.packets=frames,.bytes=(unsigned)MIN(bytes,(uint64_t)UINT32_MAX),.frames=frames};
                            [cur->_rateControl sample:cur->_autoRate rtt:rttOK?(int)rtt:-1 variation:variance gaps:gaps frames:frames traffic:traffic];
                            [cur refreshStatus];
                        }];
                    });
                    [self route];
                },^{
                    requestedStop=self->_ending;
                    [self enable:NO];
                    self->_online=NO;
                    self->_toggle.enabled=NO;
                    self->_control=nil;
                    self->_rateControl=nil;
                    self->_latencyNote=nil;
                    dispatch_async(dispatch_get_main_queue(),^{
                        [self->_rateTimer invalidate];
                        self->_rateTimer=nil;
                    });
                });
                // /cancel is global. A late error must not stop a newer viewer.
                if (RNCanClose(YES,started,!requestedStop,rc)) [c close];
                if (rc) problem=[NSString stringWithFormat:@"Соединение прервано (%d)",rc];
            }
            dispatch_async(dispatch_get_main_queue(),^{ [self complete:self->_ending?nil:problem]; });
        }
    });
}
- (void)stop {
    if (_ending) return;
    _ending=YES;
    if (active!=self) return;
    _toggle.enabled=_exit.enabled=NO;
    [self enable:NO];
    _status.text=@"Завершение сеанса…";
    if (_test) { [self complete:nil]; return; }
    atomic_store(&stopping,true);
    __weak Session *weak=self;
    _background=[UIApplication.sharedApplication beginBackgroundTaskWithExpirationHandler:^{
        [weak finishBackground];
    }];
}
- (void)finishBackground {
    if (_background!=UIBackgroundTaskInvalid) {
        [UIApplication.sharedApplication endBackgroundTask:_background];
        _background=UIBackgroundTaskInvalid;
    }
}
- (void)complete:(NSString *)problem {
    [NSNotificationCenter.defaultCenter removeObserver:self];
    [self finishBackground];
    if (active==self) {
        [self setTyping:NO];
        _input.enabled=NO;
        if (_video) UIApplication.sharedApplication.idleTimerDisabled=_keepAwake;
        [_canvas removeFromSuperview];
        [_rateTimer invalidate];
        _rateTimer=nil;
        _rateControl=nil;
        _control=nil;
        _video=nil;
        active=nil;
#if __IPHONE_OS_VERSION_MAX_ALLOWED >= 270000
        if (@available(iOS 27.0,*)) {
            if (_accessory) [self unregisterSceneAccessory:_accessory];
            _accessory=nil;
        }
#endif
    }
    void (^done)(NSString *)=self.ended;
    [self dismissViewControllerAnimated:YES completion:^{ if (done) done(problem); }];
}
@end
