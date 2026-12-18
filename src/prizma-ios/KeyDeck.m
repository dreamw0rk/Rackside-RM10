// SPDX-License-Identifier: GPL-3.0-or-later
#import "KeyDeck.h"

// Keep the glow inside the key, clear of video. No enlarged copy of a typed
// character is displayed. Animations affect only this noninteractive layer.
@interface PRKeyButton : UIButton
- (void)clearGlow;
@end
@implementation PRKeyButton {
    CALayer *_glow;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    _glow.frame=CGRectInset(self.bounds,1.5,2.5);
}
- (void)setHighlighted:(BOOL)down {
    if (down==self.highlighted) return;
    [super setHighlighted:down];
    if (down) {
        if (!_glow) {
            _glow=[CALayer layer];
            _glow.cornerRadius=8;
            _glow.borderWidth=1.5;
            _glow.backgroundColor=UIColor.systemTealColor.CGColor;
            _glow.borderColor=UIColor.whiteColor.CGColor;
            [self.layer addSublayer:_glow];
        }
        [_glow removeAllAnimations];
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        _glow.frame=CGRectInset(self.bounds,1.5,2.5);
        _glow.opacity=.48;
        [CATransaction commit];
    } else if (_glow) {
        [self clearGlow];
        if (self.hidden || !self.window) return;
        CABasicAnimation *fade=[CABasicAnimation animationWithKeyPath:@"opacity"];
        fade.fromValue=@.48;
        fade.toValue=@0;
        fade.duration=UIAccessibilityIsReduceMotionEnabled()?.075:.16;
        [_glow addAnimation:fade forKey:@"release"];
    }
}
- (void)clearGlow {
    [_glow removeAllAnimations];
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _glow.opacity=0;
    [CATransaction commit];
}
@end

static NSString *const PRMuteHaptics=@"PRMuteKeyHaptics";

// A session-only PC keypad. It never takes text focus and doesn't install
// a keyboard extension. Touch targets fill their cells including the gutters.
@implementation PRKeyDeck {
    BOOL _ru,_numbers;
    UIImpactFeedbackGenerator *_impact;
    uint8_t _pending;
    NSMutableArray<NSArray<UIButton *> *> *_rows;
    UIButton *_ctrl,*_alt,*_shift,*_layout,*_page;
    NSArray<UIButton *> *_letters;
}
- (UIButton *)key:(NSString *)title symbol:(NSString *)symbol action:(SEL)action {
    UIButton *b=[[PRKeyButton alloc] initWithFrame:CGRectZero];
    UIButtonConfiguration *cfg=UIButtonConfiguration.plainButtonConfiguration;
    cfg.contentInsets=NSDirectionalEdgeInsetsZero;
    cfg.background.backgroundColor=UIColor.tertiarySystemFillColor;
    cfg.background.cornerRadius=8;
    cfg.background.backgroundInsets=NSDirectionalEdgeInsetsMake(2.5,1.5,2.5,1.5);
    cfg.baseForegroundColor=UIColor.labelColor;
    if (symbol) cfg.image=[UIImage systemImageNamed:symbol];
    if (!cfg.image) cfg.title=title;
    b.configuration=cfg;
    b.accessibilityLabel=title;
    b.titleLabel.adjustsFontSizeToFitWidth=YES;
    b.titleLabel.minimumScaleFactor=.67;
    b.titleLabel.numberOfLines=1;
    [b addTarget:self action:@selector(keyDown:) forControlEvents:UIControlEventTouchDown];
    if (action) [b addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    [self addSubview:b];
    return b;
}
- (UIButton *)special:(NSString *)name symbol:(NSString *)icon code:(uint8_t)vk {
    UIButton *b=[self key:name symbol:icon action:@selector(specialTap:)];
    b.tag=vk;
    return b;
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    _rows=[NSMutableArray new];
    _ctrl=[self key:@"Ctrl" symbol:nil action:@selector(toggleModifier:)];
    _ctrl.tag=PRControl;
    _alt=[self key:@"Alt" symbol:nil action:@selector(toggleModifier:)];
    _alt.tag=PRAlt;
    _shift=[self key:@"Shift" symbol:@"shift" action:@selector(toggleModifier:)];
    _shift.tag=PRShift;
    [_rows addObject:@[[self special:@"Esc" symbol:nil code:27],[self special:@"Tab" symbol:nil code:9],
        _ctrl,_alt,[self special:@"Влево" symbol:@"arrow.left" code:37],
        [self special:@"Вверх" symbol:@"arrow.up" code:38],[self special:@"Вниз" symbol:@"arrow.down" code:40],
        [self special:@"Вправо" symbol:@"arrow.right" code:39]]];
    NSMutableArray *letters=[NSMutableArray new];
    for (int i=0;i<3;i++) {
        NSMutableArray *row=[NSMutableArray new];
        if (i==2) [row addObject:_shift];
        for (int j=0;j<(i==0?12:i==1?11:9);j++) {
            UIButton *b=[self key:@"" symbol:nil action:@selector(letter:)];
            [row addObject:b];
            [letters addObject:b];
        }
        if (i==2) [row addObject:[self special:@"Стереть" symbol:@"delete.left" code:8]];
        [_rows addObject:row];
    }
    _letters=letters;
    _page=[self key:@"123" symbol:nil action:@selector(page)];
    _layout=[self key:@"EN" symbol:nil action:NULL];
    _layout.showsMenuAsPrimaryAction=YES;
    [_rows addObject:@[_page,_layout,[self special:@"Пробел" symbol:@"space" code:32],
                       [self special:@"Enter" symbol:@"return" code:13]]];
    [self configureLayout];
    [self refresh];
    return self;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    CGFloat width=self.bounds.size.width,height=self.bounds.size.height/_rows.count;
    for (NSUInteger i=0;i<_rows.count;i++) {
        NSArray<UIButton *> *row=_rows[i];
        NSUInteger count=0;
        for (UIButton *b in row) if (!b.hidden) count++;
        CGFloat x=0,cell=width/count;
        if (i>0 && i<4) {
            cell=MIN(cell,width/(_ru&&!_numbers?12.:10.));
            x=(width-cell*count)/2;
            // Leave space for wide Shift and Backspace on the shorter third row.
            if (i==3) { cell=width/(count+1); x=0; }
        }
        for (NSUInteger j=0;j<row.count;j++) {
            UIButton *b=row[j];
            if (b.hidden) continue;
            CGFloat keyWidth=cell;
            if (i==3 && (j==0 || j==row.count-1)) keyWidth*=1.5;
            if (i==4) keyWidth=width*(j==2?.46:.18);
            b.frame=CGRectMake(x,i*height,keyWidth,height);
            x+=keyWidth;
        }
    }
}
- (void)prepareHaptics {
    if (self.hidden || !self.window || [NSUserDefaults.standardUserDefaults boolForKey:PRMuteHaptics]) {
        _impact=nil;
        return;
    }
    if (!_impact) {
        if (@available(iOS 17.5,*))
            _impact=[UIImpactFeedbackGenerator feedbackGeneratorWithStyle:UIImpactFeedbackStyleLight forView:self];
        else _impact=[[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
    }
    [_impact prepare];
}
- (void)didMoveToWindow {
    [super didMoveToWindow];
    [self prepareHaptics];
}
- (void)setHidden:(BOOL)hidden {
    [super setHidden:hidden];
    if (hidden) {
        for (NSArray *row in _rows) for (PRKeyButton *key in row) {
            [key cancelTrackingWithEvent:nil];
            [key clearGlow];
        }
    }
    [self prepareHaptics];
}
- (void)keyDown:(UIButton *)key {
    // A local physical cue only. Sending still requires touch-up inside.
    if (!_impact || self.hidden || !self.window) return;
    if (@available(iOS 17.5,*)) [_impact impactOccurredAtLocation:key.center];
    else [_impact impactOccurred];
    [_impact prepare];
}
- (void)configureLayout {
    __weak PRKeyDeck *weak=self;
    NSMutableArray *choices=[NSMutableArray new];
    for (int i=0;i<2;i++) {
        BOOL ru=i==1;
        NSString *title=ru?@"Русская (ЙЦУКЕН)":@"English (US)";
        UIAction *choice=[UIAction actionWithTitle:title image:nil identifier:nil handler:^(UIAction *action) {
            PRKeyDeck *deck=weak;
            if (!deck) return;
            deck->_ru=ru;
            [deck configureLayout];
            [deck reset];
        }];
        choice.state=ru==_ru?UIMenuElementStateOn:UIMenuElementStateOff;
        [choices addObject:choice];
    }
    UIMenu *labels=[UIMenu menuWithTitle:@"Подписи клавиш" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:choices];
    NSMutableArray *commands=[NSMutableArray new];
    NSArray *names=@[@"Alt + Shift",@"Ctrl + Shift",@"Win + Пробел"];
    for (int i=0;i<3;i++) {
        PRStroke stroke=(PRStroke[]){{0xa0,PRAlt},{0xa0,PRControl},{32,PRWindows}}[i];
        [commands addObject:[UIAction actionWithTitle:names[i] image:nil identifier:nil handler:^(UIAction *action) {
            [weak reset];
            [weak emit:stroke];
        }]];
    }
    UIMenu *host=[UIMenu menuWithTitle:@"Отправить на ПК" image:nil identifier:nil options:UIMenuOptionsDisplayInline children:commands];
    UIAction *haptics=[UIAction actionWithTitle:@"Тактильный отклик" image:[UIImage systemImageNamed:@"waveform"]
        identifier:nil handler:^(UIAction *action) {
            PRKeyDeck *deck=weak;
            if (!deck) return;
            NSUserDefaults *settings=NSUserDefaults.standardUserDefaults;
            [settings setBool:![settings boolForKey:PRMuteHaptics] forKey:PRMuteHaptics];
            [deck prepareHaptics];
            [deck configureLayout];
            [deck->_impact impactOccurred];
        }];
    haptics.state=[NSUserDefaults.standardUserDefaults boolForKey:PRMuteHaptics]?UIMenuElementStateOff:UIMenuElementStateOn;
    _layout.menu=[UIMenu menuWithChildren:@[labels,host,haptics]];
    UIButtonConfiguration *layout=_layout.configuration;
    layout.title=_ru?@"RU":@"EN";
    _layout.configuration=layout;
    _layout.accessibilityLabel=_ru?@"Русская раскладка, сменить язык":@"Английская раскладка, сменить язык";
}
- (void)refresh {
    BOOL shift=(_pending&PRShift)!=0;
    NSArray<NSString *> *lines=PRLegends(_ru,_numbers,shift);
    NSUInteger index=0;
    for (int i=0;i<3;i++) {
        NSString *line=lines[i];
        for (int j=0;j<(i==0?12:i==1?11:9);j++) {
            UIButton *key=_letters[index++];
            key.hidden=j>=line.length;
            if (key.hidden) continue;
            unichar c=[line characterAtIndex:j];
            key.tag=c;
            NSString *s=[NSString stringWithCharacters:&c length:1];
            key.accessibilityLabel=s;
            UIButtonConfiguration *cfg=key.configuration;
            cfg.title=s;
            cfg.background.backgroundColor=UIColor.secondarySystemFillColor;
            key.configuration=cfg;
        }
    }
    UIButtonConfiguration *page=_page.configuration;
    page.title=_numbers?(_ru?@"АБВ":@"ABC"):@"123";
    _page.configuration=page;
    _page.accessibilityLabel=_numbers?@"Буквы":@"Цифры и знаки";
    for (UIButton *b in @[_ctrl,_alt,_shift]) {
        BOOL on=(_pending&b.tag)!=0;
        UIButtonConfiguration *cfg=b.configuration;
        cfg.background.backgroundColor=on?UIColor.labelColor:UIColor.tertiarySystemFillColor;
        cfg.baseForegroundColor=on?UIColor.systemBackgroundColor:UIColor.labelColor;
        if (b==_shift) {
            cfg.image=_numbers?nil:[UIImage systemImageNamed:on?@"shift.fill":@"shift"];
            cfg.title=_numbers?(on?@"123":@"#+="):nil;
            b.accessibilityLabel=_numbers?@"Другие знаки":@"Shift";
        }
        b.configuration=cfg;
        b.accessibilityTraits=UIAccessibilityTraitButton|(on?UIAccessibilityTraitSelected:0);
        b.accessibilityValue=on?@"Для следующей клавиши":nil;
    }
    [self setNeedsLayout];
}
- (void)reset { _numbers=NO; _pending=0; [self refresh]; }
- (void)page { _numbers=!_numbers; _pending=0; [self refresh]; }
- (void)toggleModifier:(UIButton *)b {
    _pending^=b.tag;
    [self refresh];
}
- (void)emit:(PRStroke)stroke {
    if (self.hidden || !self.window || !_sendStroke) return;
    uint8_t pending=_pending;
    _pending=0;
    if (pending) [self refresh];
    if (!_sendStroke(stroke)) {
        UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,@"Не удалось передать нажатие");
        if (_impact) [[[UINotificationFeedbackGenerator alloc] init] notificationOccurred:UINotificationFeedbackTypeWarning];
    }
}
- (void)specialTap:(UIButton *)b {
    [self emit:(PRStroke){b.tag,_numbers?_pending&~PRShift:_pending}];
}
- (void)letter:(UIButton *)b {
    PRStroke stroke=PRCharacter((unichar)b.tag,_ru);
    // Shift on the numbers page selects the alternate symbols. The
    // character map already specifies which ones need a physical Shift.
    stroke.mods|=_pending&(PRControl|PRAlt);
    [self emit:stroke];
}
@end
