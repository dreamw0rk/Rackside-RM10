// SPDX-License-Identifier: GPL-3.0-or-later
#import "SessionStrip.h"

NSArray<NSString *> *PZPresetNames(void) {
    return @[@"Своё",@"Максимум",@"Чёткость",@"Работа",@"Баланс",@"Слабая сеть"];
}
NSArray<NSNumber *> *PZPresetTags(void) {
    return @[@0,@1,@5,@2,@4,@3];
}
NSArray<NSNumber *> *PZFavoriteDefaults(void) {
    return @[@(RNTaskSwitch),@(RNRemoteEnd),@(RNShowDesktop)];
}
NSString *PZFavoriteTitle(NSInteger tag, NSArray *rows) {
    if (tag>=101 && tag<=106 && (NSUInteger)(tag-101)<rows.count) {
        NSArray *row=rows[tag-101];
        if ([row[0] intValue]) return RNChordTitle(RNRowChord(row));
    }
    switch (tag) {
        case RNTaskSwitch:return @"Alt + Tab";
        case RNTaskManager:return @"Ctrl + Shift + Esc";
        case RNRemoteEnd:return @"Ctrl + Alt + End";
        case RNRemoteDelete:return @"Ctrl + Alt + Delete";
        case RNRemoteBreak:return @"Ctrl + Alt + Pause";
        case RNChangeLanguage:return @"Win + Пробел";
        case RNShowDesktop:return @"Win + D";
        case RNRemoteStart:return @"Win";
        default:return nil;
    }
}
BOOL PZAtRevealEdge(NSPoint p, NSRect b) {
    return !NSIsEmptyRect(b) && fabs(p.x-NSMidX(b))<=MIN(160,NSWidth(b)*.25) &&
        p.y>=NSMaxY(b)-24 && p.y<=NSMaxY(b);
}

@implementation PZSessionStrip {
    NSTextField *_summary;
    NSButton *_input,*_language,*_lens,*_paste,*_copy,*_pin,*_agent;
}
- (NSButton *)icon:(NSString *)symbol label:(NSString *)title left:(CGFloat)x action:(PZStripAction)tag {
    NSButton *button=[NSButton buttonWithImage:[NSImage imageWithSystemSymbolName:symbol accessibilityDescription:nil]
                                       target:self action:@selector(pressed:)];
    button.tag=tag;
    button.bordered=NO;
    button.frame=NSMakeRect(x,58,34,32);
    button.symbolConfiguration=[NSImageSymbolConfiguration configurationWithPointSize:16 weight:NSFontWeightMedium];
    button.toolTip=button.accessibilityLabel=title;
    [self addSubview:button];
    return button;
}
- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    self.material=NSVisualEffectMaterialPopover;
    self.blendingMode=NSVisualEffectBlendingModeWithinWindow;
    self.state=NSVisualEffectStateActive;
    self.wantsLayer=YES;
    self.layer.cornerRadius=18;
    self.layer.cornerCurve=kCACornerCurveContinuous;
    self.layer.borderWidth=1;
    self.layer.borderColor=[NSColor colorWithWhite:.52 alpha:.32].CGColor;
    self.layer.masksToBounds=YES;
    self.hidden=YES;
    _input=[self icon:@"keyboard" label:@"Передача ввода  ⌘K" left:12 action:PZInput];
    _input.title=@"Ввод";
    _input.imagePosition=NSImageLeft;
    _input.frame=NSMakeRect(10,58,76,32);
    _quality=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(96,56,230,34) pullsDown:NO];
    [_quality addItemsWithTitles:PZPresetNames()];
    _quality.autoenablesItems=NO;
    _quality.accessibilityLabel=@"Качество сеанса";
    for (NSInteger i=0;i<_quality.numberOfItems;i++) {
        NSMenuItem *item=[_quality itemAtIndex:i];
        item.tag=PZPresetTags()[i].integerValue;
        item.enabled=i!=0;
        item.toolTip=item.title;
    }
    _quality.tag=PZQuality;
    _quality.target=self;
    _quality.action=@selector(pressed:);
    [self addSubview:_quality];
    _language=[self icon:@"globe" label:@"Сменить раскладку  ⌘L" left:338 action:PZLanguage];
    _language.imagePosition=NSImageLeft;
    _language.frame=NSMakeRect(338,58,70,32);
    _lens=[self icon:@"plus.magnifyingglass" label:@"Лупа 2×  ⌘G" left:412 action:PZMagnify];
    _copy=[self icon:@"text.viewfinder" label:@"Скопировать текст с видео  ⇧⌘C" left:452 action:PZCopy];
    _paste=[self icon:@"doc.on.clipboard" label:@"Ввести текст с Mac  ⇧⌘V" left:491 action:PZPaste];
    [self icon:@"chart.bar.fill" label:@"Подробная панель  ⌘I" left:532 action:PZStats];
    [self icon:@"slider.horizontal.3" label:@"Устройство  ⇧⌘U" left:570 action:PZDevice];
    _pin=[self icon:@"pin" label:@"Закрепить панель" left:619 action:PZPin];
    [self icon:@"xmark.circle.fill" label:@"Скрыть панель  ⌘J" left:660 action:PZClose];
    NSBox *line=[NSBox new];
    line.boxType=NSBoxSeparator;
    line.frame=NSMakeRect(16,49,672,1);
    [self addSubview:line];
    NSButton *edit=[self icon:@"star" label:@"Настроить избранные сочетания" left:0 action:PZFavorites];
    edit.title=@"Избранное";
    edit.imagePosition=NSImageLeft;
    edit.frame=NSMakeRect(9,9,127,34);
    edit.contentTintColor=NSColor.controlAccentColor;
    NSMutableArray *keys=[NSMutableArray array];
    for (NSInteger i=0;i<3;i++) {
        NSButton *button=[NSButton buttonWithTitle:@"" target:self action:@selector(send:)];
        button.frame=NSMakeRect(139+i*184,9,181,34);
        button.font=[NSFont systemFontOfSize:13 weight:NSFontWeightMedium];
        button.cell.lineBreakMode=NSLineBreakByTruncatingTail;
        [self addSubview:button];
        [keys addObject:button];
    }
    _keys=[keys copy];
    for (NSView *item in self.subviews) [item setFrameOrigin:NSMakePoint(NSMinX(item.frame),NSMinY(item.frame)+22)];
    _summary=[NSTextField labelWithString:@""];
    _summary.frame=NSMakeRect(16,6,568,20);
    _summary.lineBreakMode=NSLineBreakByTruncatingTail;
    _agent=[NSButton buttonWithTitle:@"MCP…" target:self action:@selector(pressed:)];
    _agent.tag=PZAgentAccess;
    _agent.frame=NSMakeRect(593,3,96,28);
    _agent.toolTip=_agent.accessibilityLabel=@"Доступ агента к открытому сеансу";
    [self addSubview:_agent];
    _summary.font=[NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightMedium];
    _summary.textColor=NSColor.secondaryLabelColor;
    _summary.alignment=NSTextAlignmentCenter;
    [self addSubview:_summary];
    _rejoin=[NSButton buttonWithTitle:@"Переподключиться" target:self action:@selector(pressed:)];
    _rejoin.tag=PZRejoin;
    _rejoin.controlSize=NSControlSizeSmall;
    _rejoin.frame=NSMakeRect(530,4,159,26);
    _rejoin.toolTip=@"Применить параметры потока без смены HDMI. После подключения включите ввод по ⌘K.";
    _rejoin.hidden=YES;
    [self addSubview:_rejoin];
    return self;
}
- (void)showRejoin:(BOOL)pending {
    _rejoin.hidden=!pending;
    _agent.hidden=pending;
    _summary.frame=NSMakeRect(16,6,pending ? 504 : 568,20);
    _summary.alignment=pending ? NSTextAlignmentLeft : NSTextAlignmentCenter;
}
- (void)setNote:(NSString *)note { _summary.stringValue=note ?: @""; }
- (NSString *)note { return _summary.stringValue; }
- (void)configureKeys:(NSArray *)tags rows:(NSArray *)rows {
    for (NSInteger i=0;i<3;i++) {
        NSButton *button=_keys[i];
        NSInteger tag=i<(NSInteger)tags.count ? [tags[i] integerValue] : 0;
        NSString *title=PZFavoriteTitle(tag,rows);
        button.title=title ?: @"＋ Добавить";
        button.tag=title ? tag : 0;
        button.toolTip=button.accessibilityLabel=title ? [@"Отправить на ПК  " stringByAppendingString:title] : @"Настроить избранное";
    }
}
- (void)updateInput:(BOOL)forwarding typing:(BOOL)typing language:(NSString *)language
               lens:(BOOL)lens available:(BOOL)available pinned:(BOOL)pinned {
    _input.contentTintColor=forwarding ? NSColor.controlAccentColor : NSColor.secondaryLabelColor;
    _input.toolTip=_input.accessibilityLabel=forwarding ? @"Отключить ввод  ⌘K" : @"Включить ввод  ⌘K";
    _input.image=[NSImage imageWithSystemSymbolName:forwarding ? @"keyboard.fill" : @"keyboard" accessibilityDescription:nil];
    _language.title=language ?: @"EN?";
    _language.toolTip=_language.accessibilityLabel=[_language.title hasSuffix:@"?"] ?
        @"Уточнить язык ПК без нажатий на RM10" : @"Сменить язык ПК  ⌘L  ·  ⌥ и щелчок — уточнить язык";
    _language.enabled=_paste.enabled=forwarding && !typing;
    _agent.enabled=_copy.enabled=!typing;
    _lens.enabled=available;
    _lens.contentTintColor=lens ? NSColor.controlAccentColor : NSColor.labelColor;
    _pin.contentTintColor=pinned ? NSColor.controlAccentColor : NSColor.labelColor;
    _pin.image=[NSImage imageWithSystemSymbolName:pinned ? @"pin.fill" : @"pin" accessibilityDescription:nil];
    _pin.toolTip=_pin.accessibilityLabel=pinned ? @"Открепить панель" : @"Закрепить панель";
    for (NSButton *button in _keys) button.enabled=button.tag ? forwarding && !typing : YES;
}
- (void)pressed:(NSControl *)sender { if (_action) _action(sender.tag,sender); }
- (void)send:(NSControl *)sender { if (_action) _action(sender.tag ? PZSendFavorite : PZFavorites,sender); }
@end
