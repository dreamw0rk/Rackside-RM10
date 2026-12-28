// SPDX-License-Identifier: GPL-3.0-or-later
#import "Preferences.h"

@implementation PZSetting
+ (instancetype)setting:(NSString *)title symbol:(NSString *)glyph items:(NSArray<NSMenuItem *> *)items {
    PZSetting *row=[PZSetting new];
    row->_name=title.copy;row->_symbol=glyph.copy;row->_choices=items.copy;
    return row;
}
@end

static PZSurface *panel(NSView *parent,NSRect frame) {
    PZSurface *p=[[PZSurface alloc] initWithFrame:frame];
    [parent addSubview:p];return p;
}
static NSTextField *titleAt(NSView *parent,NSString *value,CGFloat size,CGFloat weight,NSColor *ink,NSRect frame) {
    NSTextField *t=PZLabel(parent,value,size,weight,ink);t.frame=frame;
    return t;
}
static void lockMark(NSView *parent,CGFloat x,CGFloat y,CGFloat size) {
    NSImageView *logo=[NSImageView imageViewWithImage:PZAppIcon()];
    logo.frame=NSMakeRect(x-size/2,y-size/2,size,size);
    logo.imageScaling=NSImageScaleProportionallyUpOrDown;
    logo.accessibilityElement=NO;
    [parent addSubview:logo];
    CGFloat side=round(size*.35);
    PZSurface *badge=panel(parent,NSMakeRect(x+size*.33-side/2,y+size*.32-side/2,side,side));
    badge.outline=NO;badge.radius=side/2.;badge.fill=PZBackground();
    PZSurface *inside=panel(badge,NSInsetRect(badge.bounds,2,2));
    inside.outline=NO;inside.radius=side/2.-2;inside.fill=PZPair(0x176ede,0x207efd);
    PZSymbol(inside,@"lock.fill",size*.15,NSColor.whiteColor).frame=inside.bounds;
}
static NSTextField *headingAt(NSView *p,NSString *text,CGFloat y) {
    return titleAt(p,text,15,NSFontWeightSemibold,PZInk(),NSMakeRect(45,y-10,636,23));
}
static PZSurface *content(NSRect frame) {
    PZSurface *p=[[PZSurface alloc] initWithFrame:frame];
    p.outline=NO;p.radius=0;p.fill=PZPair(0xf7f8fb,0x1f2024);
    return p;
}
NSString *PZAgentRegistration(NSString *helper,BOOL claude) {
    if (!helper.isAbsolutePath || ![helper.lastPathComponent isEqual:@"prizma-mcp"] ||
        [helper rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location!=NSNotFound ||
        [helper rangeOfCharacterFromSet:NSCharacterSet.newlineCharacterSet].location!=NSNotFound) return nil;
    // Quote even spaces, apostrophes, $(), backticks and shell metacharacters.
    NSString *quoted=[helper stringByReplacingOccurrencesOfString:@"'" withString:@"'\\''"];
    NSString *prefix=claude ? @"claude mcp add --transport stdio --scope local prizma --" :
                             @"codex mcp add prizma --";
    return [NSString stringWithFormat:@"%@ '%@'",prefix,quoted];
}

static NSString *const paneKey=@"PrizmaSettingsPaneV1";
static NSString *const clientKey=@"PrizmaMCPClientV1";
static const CGFloat pageWidth=726,barHeight=87,pageHeight=587;
@implementation PZPreferences {
    NSUserDefaults *_defaults;
    NSPasteboard *_board;
    NSString *_helper,*_profile;
    NSArray<NSArray<PZSetting *> *> *_pages;
    NSArray<PZButton *> *_tabs;
    NSScrollView *_scroll;
    PZSurface *_body;
    NSMutableArray<NSControl *> *_controls;
    NSTextField *_stateLabel,*_summary,*_clientHelp;
    NSImageView *_stateSymbol;
    NSSegmentedControl *_client;
    PZButton *_copy;
    PZAgentState _state;
    BOOL _paused;
    NSUInteger _copyRevision;
}
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults
                           pages:(NSArray<NSArray<PZSetting *> *> *)pages
                          helper:(NSString *)helper
                      pasteboard:(NSPasteboard *)board {
    NSRect bounds=NSScreen.mainScreen.visibleFrame;
    CGFloat height=MIN(pageHeight+barHeight,MAX(394,NSHeight(bounds)-40));
    NSRect frame=NSMakeRect(0,0,pageWidth,height);
    NSWindow *w=[[NSWindow alloc] initWithContentRect:frame
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskFullSizeContentView
        backing:NSBackingStoreBuffered defer:NO];
    if (!(self=[super initWithWindow:w])) return nil;
    _defaults=defaults;_pages=pages.copy;_helper=helper.copy;_board=board;
    w.titlebarAppearsTransparent=YES;
    w.titleVisibility=NSWindowTitleHidden;
    w.titlebarSeparatorStyle=NSTitlebarSeparatorStyleNone;
    w.releasedWhenClosed=NO;w.delegate=self;
    w.collectionBehavior=NSWindowCollectionBehaviorFullScreenAuxiliary;
    PZSurface *root=content(frame);w.contentView=root;
    PZSurface *bar=panel(root,NSMakeRect(0,0,pageWidth,barHeight));
    bar.outline=NO;bar.radius=0;bar.fill=PZPair(0xedf0f6,0x292b31);
    bar.inset=0;bar.rules=@[@(barHeight-1)];
    NSMutableArray *tabs=[NSMutableArray array];
    NSArray *names=@[@"Основные",@"Изображение",@"Ввод",@"MCP"];
    NSArray *glyphs=@[@"gearshape",@"display",@"keyboard",@"puzzlepiece.extension"];
    for (NSInteger i=0;i<4;i++) {
        PZButton *b=PZAction(bar,self,@selector(tab:),names[i],glyphs[i],PZTab);
        b.tag=i;b.symbolSize=20;b.font=[NSFont systemFontOfSize:12.5 weight:NSFontWeightMedium];
        CGFloat width=i==1?110:i==3?74:90;
        b.frame=NSMakeRect(round(pageWidth/2+(i-1.5)*105-width/2),11,width,63);
        b.accessibilityLabel=names[i];b.identifier=[NSString stringWithFormat:@"settings.%ld",(long)i];
        [tabs addObject:b];
    }
    _tabs=tabs.copy;
    _scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(0,barHeight,pageWidth,height-barHeight)];
    _scroll.hasVerticalScroller=YES;_scroll.autohidesScrollers=YES;
    _scroll.scrollerStyle=NSScrollerStyleOverlay;_scroll.drawsBackground=NO;
    _scroll.automaticallyAdjustsContentInsets=NO;
    [root addSubview:_scroll];
    [w center];
    NSInteger index=[defaults objectForKey:paneKey]?[defaults integerForKey:paneKey]:PZAgentPane;
    [self selectPane:index>=0 && index<=PZAgentPane?index:PZAgentPane];
    return self;
}
- (void)tab:(PZButton *)sender { [self selectPane:(PZPane)sender.tag]; }
- (void)selectPane:(PZPane)index {
    if (index<0 || index>PZAgentPane) return;
    if (_body && _selectedPane==index) { [self refresh];return; }
    if (_body) [_defaults setInteger:index forKey:paneKey];
    _selectedPane=index;
    self.window.title=[@"Настройки Prizma · " stringByAppendingString:_tabs[index].title];
    for (PZButton *tab in _tabs) {
        tab.selected=tab.tag==index;tab.accessibilitySelected=tab.selected;
    }
    _copyRevision++;
    _stateLabel=_summary=_clientHelp=nil;_stateSymbol=nil;_copy=nil;_client=nil;
    _controls=[NSMutableArray array];
    _body=content(NSMakeRect(0,0,pageWidth,pageHeight));
    _scroll.documentView=_body;
    if (index==PZAgentPane) [self buildAgent];
    else [self buildRows:_pages[index]];
    [_body scrollPoint:NSZeroPoint];
    [self refresh];
}
- (void)buildAgent {
    lockMark(_body,76,58,74);
    titleAt(_body,@"Доступ агента",24,NSFontWeightBold,PZInk(),NSMakeRect(127,28,324,36));
    titleAt(_body,@"MCP-сервер встроен в Prizma и работает на этом Mac.",13.5,NSFontWeightRegular,
        PZSecondary(),NSMakeRect(127,63,550,23));
    PZSurface *status=panel(_body,NSMakeRect(552,30,128,27));
    status.outline=NO;status.radius=13.5;status.fill=PZPair(0xe8eaf0,0x33353c);
    _stateSymbol=PZSymbol(status,@"lock.fill",11,PZSecondary());
    _stateSymbol.frame=NSMakeRect(10,4,18,19);
    _stateLabel=titleAt(status,@"",12.5,NSFontWeightMedium,PZSecondary(),NSMakeRect(31,5,94,19));
    _stateLabel.accessibilityLabel=@"Доступ агента";
    headingAt(_body,@"Подключение клиента",126);
    PZSurface *client=panel(_body,NSMakeRect(46,148,634,108));client.rules=@[@54];
    PZSymbol(client,@"app.connected.to.app.below.fill",15,PZSecondary()).frame=NSMakeRect(16,16,22,22);
    titleAt(client,@"Клиент MCP",14,NSFontWeightMedium,PZInk(),NSMakeRect(48,17,257,22));
    _client=[NSSegmentedControl segmentedControlWithLabels:@[@"Codex",@"Claude Code"]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(clientChanged:)];
    _client.accessibilityLabel=@"Клиент MCP для команды настройки";
    _client.controlSize=NSControlSizeLarge;
    _client.segmentDistribution=NSSegmentDistributionFillEqually;
    _client.selectedSegment=[_defaults boolForKey:clientKey]?1:0;
    _client.frame=NSMakeRect(368,10,249,34);
    [client addSubview:_client];
    PZSymbol(client,@"terminal",15,PZSecondary()).frame=NSMakeRect(16,70,22,22);
    titleAt(client,@"Команда для Терминала",14,NSFontWeightMedium,PZInk(),NSMakeRect(48,71,300,23));
    _copy=PZAction(client,self,@selector(copyLine:),@"Скопировать",@"doc.on.doc",PZCompact);
    _copy.accessibilityLabel=@"Скопировать команду настройки MCP";
    _copy.contentTintColor=PZAccent();_copy.font=[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];
    _copy.symbolSize=13;_copy.frame=NSMakeRect(465,65,152,32);
    _clientHelp=titleAt(_body,@"",13,NSFontWeightRegular,PZSecondary(),NSMakeRect(47,265,634,39));
    _clientHelp.maximumNumberOfLines=2;_clientHelp.lineBreakMode=NSLineBreakByWordWrapping;
    [self clientChanged:nil];
    headingAt(_body,@"Правила доступа",324);
    PZSurface *rules=panel(_body,NSMakeRect(46,346,634,174));rules.rules=@[@43.5,@87,@130.5];
    NSArray *names=@[@"Подтверждение",@"Время доступа",@"При смене приложения",@"Остановить доступ"];
    NSArray *syms=@[@"hand.raised",@"timer",@"pause.circle",@"stop.circle"];
    NSArray *values=@[@"При каждом запросе доступа",@"5 минут",@"Пауза"];
    for (int i=0;i<4;i++) {
        CGFloat y=round(22+i*43.3);
        PZSymbol(rules,syms[i],15,PZSecondary()).frame=NSMakeRect(16,y-11,22,22);
        titleAt(rules,names[i],14,NSFontWeightRegular,PZInk(),NSMakeRect(48,y-10,269,23));
        if (i<3) {
            NSTextField *val=titleAt(rules,values[i],13.5,NSFontWeightMedium,PZSecondary(),NSMakeRect(320,y-10,296,22));
            val.alignment=NSTextAlignmentRight;
        } else {
            PZSurface *key=panel(rules,NSMakeRect(573,y-11,42,22));key.radius=6;key.fill=PZPair(0xf0f1f5,0x3a3c44);
            titleAt(key,@"Esc",12.5,NSFontWeightMedium,PZInk(),NSMakeRect(0,2,42,19)).alignment=NSTextAlignmentCenter;
        }
    }
    PZSymbol(_body,@"info.circle",14,PZAccent()).frame=NSMakeRect(46,538,20,22);
    titleAt(_body,@"В открытом сеансе выберите «Сеанс → Доступ агента (MCP)…».",
        13,NSFontWeightRegular,PZSecondary(),NSMakeRect(71,539,614,22));
}


- (NSString *)availableCommand {
    if (![[NSFileManager defaultManager] isExecutableFileAtPath:_helper] ||
        [_helper.pathComponents containsObject:@"AppTranslocation"]) return nil;
    return PZAgentRegistration(_helper,_client.selectedSegment==1);
}
- (void)clientChanged:(id)sender {
    _copyRevision++;
    BOOL claude=_client.selectedSegment==1;
    if (sender) [_defaults setBool:claude forKey:clientKey];
    NSString *line=[self availableCommand];
    _copy.title=@"Скопировать";_copy.glyph=@"doc.on.doc";_copy.enabled=line!=nil;
    _copy.toolTip=line ?: @"Сервер недоступен по постоянному пути";
    _clientHelp.stringValue=!line ? @"Поместите полное приложение Prizma в «Программы» и откройте его заново." :
        claude ? @"Выполните команду в папке проекта. Затем откройте новый сеанс Claude Code." :
                 @"Выполните команду на этом Mac, затем откройте новый чат в Codex.";
}
- (void)copyLine:(id)sender {
    NSString *command=[self availableCommand];
    if (!command) { [self clientChanged:nil];return; }
    NSPasteboard *board=_board ?: NSPasteboard.generalPasteboard;
    [board clearContents];
    if (![board setString:command forType:NSPasteboardTypeString]) {
        _clientHelp.stringValue=@"Не удалось скопировать команду. Повторите попытку.";return;
    }
    _copy.title=@"Скопировано";_copy.glyph=@"checkmark";
    NSUInteger revision=++_copyRevision;
    __weak PZPreferences *weak=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        PZPreferences *p=weak;
        if (p && revision==p->_copyRevision) [p clientChanged:nil];
    });
}
- (void)buildRows:(NSArray<PZSetting *> *)rows {
    titleAt(_body,_tabs[_selectedPane].title,24,NSFontWeightBold,PZInk(),NSMakeRect(44,31,414,35));
    _summary=titleAt(_body,@"",13,NSFontWeightMedium,PZSecondary(),NSMakeRect(352,41,328,22));
    _summary.alignment=NSTextAlignmentRight;
    CGFloat rowHeight=MIN(63,floor(430./MAX(1,rows.count)));
    PZSurface *list=panel(_body,NSMakeRect(46,91,634,rows.count*rowHeight));
    NSMutableArray *rules=[NSMutableArray array];
    NSInteger i=0;
    for (PZSetting *row in rows) {
        CGFloat y=round((i+.5)*rowHeight);
        if (i) [rules addObject:@(rowHeight*i)];
        NSControl *control;
        BOOL choice=row.choices.count>1;
        if (choice) {
            NSPopUpButton *picker=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(332,y-16,285,32) pullsDown:NO];
            picker.autoenablesItems=NO;
            for (NSMenuItem *item in row.choices) [picker addItemWithTitle:item.title];
            control=picker;
        } else {
            NSSwitch *toggle=[NSSwitch new];toggle.controlSize=NSControlSizeSmall;[toggle sizeToFit];
            [toggle setFrameOrigin:NSMakePoint(613-NSWidth(toggle.frame),round(y-NSHeight(toggle.frame)/2))];
            control=toggle;
        }
        PZSymbol(list,row.symbol,15,PZSecondary()).frame=NSMakeRect(16,y-11,22,22);
        NSTextField *label=titleAt(list,row.name,14,NSFontWeightRegular,PZInk(),NSMakeRect(48,y-10,choice?276:497,23));
        label.toolTip=control.toolTip=row.choices.firstObject.toolTip;
        control.target=self;control.action=@selector(perform:);control.tag=i++;
        control.accessibilityLabel=row.name;
        [_controls addObject:control];
        [list addSubview:control];
    }
    list.rules=rules;
    NSString *note=_selectedPane==PZGeneralPane ? @"Автовыбор учитывает VPN, внешний монитор и локальную сеть." :
        _selectedPane==PZImagePane ? @"Масштаб и резкость меняются на Mac. Новые параметры потока применятся при подключении." :
        @"Локальный курсор переносится при уверенном распознавании. Управление агентом настраивается отдельно в MCP.";
    NSTextField *help=titleAt(_body,note,13,NSFontWeightRegular,PZSecondary(),
        NSMakeRect(47,NSMaxY(list.frame)+14,630,44));
    help.maximumNumberOfLines=2;help.lineBreakMode=NSLineBreakByWordWrapping;
}
- (void)perform:(NSControl *)sender {
    if (_selectedPane==PZAgentPane || ![_controls containsObject:sender]) return;
    PZSetting *row=_pages[_selectedPane][sender.tag];
    NSInteger which=row.choices.count==1?0:[(NSPopUpButton *)sender indexOfSelectedItem];
    if (which>=0 && which<(NSInteger)row.choices.count) {
        NSMenuItem *item=row.choices[which];
        if (_validateAction && _validateAction(item) && _performAction) _performAction(item);
    }
    [self refresh];
}
- (void)refresh {
    if (_selectedPane==PZAgentPane) {
        NSString *state=_paused?@"Пауза":@[@"Выключен",@"Ожидание",@"Запрос",@"Просмотр",@"Управление"][_state];
        if ([_stateLabel.stringValue isEqual:state]) return;
        _stateLabel.stringValue=state;
        NSString *glyph=_paused?@"pause.circle.fill":@[@"lock.fill",@"timer",@"hand.raised.fill",@"eye",@"keyboard"][_state];
        _stateSymbol.image=[NSImage imageWithSystemSymbolName:glyph accessibilityDescription:nil];
        _stateLabel.textColor=_stateSymbol.contentTintColor=(_state==PZAgentOff)?PZSecondary():PZAccent();
        return;
    }
    if (!_body) return;
    _summary.stringValue=_profile.length?[@"Профиль · " stringByAppendingString:_profile]:@"";
    for (NSControl *control in _controls) {
        NSArray *choices=_pages[_selectedPane][control.tag].choices;
        NSMenuItem *item=choices.firstObject;
        control.enabled=item && _validateAction && _validateAction(item);
        if (choices.count==1) [(NSSwitch *)control setState:item.state];
        else {
            NSPopUpButton *picker=(NSPopUpButton *)control;
            for (NSUInteger i=0;i<choices.count;i++) {
                NSMenuItem *value=choices[i];
                if (value.state==NSControlStateValueOn) {
                    [picker selectItemAtIndex:i];
                    control.toolTip=value.toolTip;
                }
            }
        }
    }
}
- (void)updateProfile:(NSString *)profile state:(PZAgentState)state paused:(BOOL)paused {
    _state=state;_paused=paused;_profile=profile.copy;
    [self refresh];
}
- (void)windowDidBecomeKey:(NSNotification *)note { [self refresh]; }
@end


// Only the explicit approval button may end the sheet with NSModalResponseOK.
// A pending request can expire, disconnect, be denied or be cancelled by Esc.
@implementation PZGrantPanel
- (instancetype)initWithHost:(NSString *)host code:(NSString *)code control:(BOOL)control {
    if (code.length!=6) return nil;
    NSRect frame=NSMakeRect(0,0,482,512);
    if (!(self=[super initWithContentRect:frame styleMask:NSWindowStyleMaskBorderless
        backing:NSBackingStoreBuffered defer:NO])) return nil;
    self.releasedWhenClosed=NO;
    self.title=control?@"Разрешить управление?":@"Разрешить просмотр?";
    self.opaque=NO;self.backgroundColor=NSColor.clearColor;self.hasShadow=YES;
    PZSurface *p=content(frame);p.fill=PZBackground();p.radius=23;p.outline=YES;
    self.contentView=p;
    lockMark(p,241,52,68);
    titleAt(p,self.title,22,NSFontWeightBold,PZInk(),NSMakeRect(14,94,454,31)).alignment=NSTextAlignmentCenter;
    NSString *summary=[NSString stringWithFormat:@"%@   ·   RM10   ·   5 минут",host];
    NSTextField *target=titleAt(p,summary,14,NSFontWeightMedium,PZSecondary(),NSMakeRect(20,130,442,22));
    target.alignment=NSTextAlignmentCenter;target.toolTip=summary;target.lineBreakMode=NSLineBreakByTruncatingMiddle;
    titleAt(p,@"Сверьте код с сообщением агента в чате",14,NSFontWeightRegular,
        PZInk(),NSMakeRect(18,171,446,22)).alignment=NSTextAlignmentCenter;
    for (int i=0;i<6;i++) {
        CGFloat x=98+i*48+(i>=3?6:0);
        PZSurface *tile=panel(p,NSMakeRect(x,201,40,46));
        tile.radius=10;tile.fill=PZPair(0xeaf2ff,0x2d415f);tile.outline=NO;
        NSTextField *cell=titleAt(tile,[code substringWithRange:NSMakeRange(i,1)],23,NSFontWeightSemibold,
            PZPair(0x1358b6,0xa6ceff),NSMakeRect(0,8,40,32));
        cell.alignment=NSTextAlignmentCenter;cell.font=[NSFont monospacedSystemFontOfSize:23 weight:NSFontWeightSemibold];
        if (!i) cell.accessibilityLabel=[@"Код подтверждения · " stringByAppendingString:code];
        else cell.accessibilityElement=NO;
    }
    PZSymbol(p,@"display",16,PZSecondary()).frame=NSMakeRect(29,272,24,23);
    titleAt(p,@"Агент увидит весь экран RM10, включая окна",14,NSFontWeightMedium,
        PZInk(),NSMakeRect(63,272,402,21));
    titleAt(p,@"поверх Citrix. Экран Mac останется скрыт.",14,NSFontWeightRegular,
        PZSecondary(),NSMakeRect(63,292,402,22));
    PZSymbol(p,control?@"keyboard":@"lock",16,PZSecondary()).frame=NSMakeRect(29,326,24,24);
    titleAt(p,control?@"Агент сможет управлять мышью и клавиатурой.":@"Агент не сможет управлять мышью и клавиатурой.",
        14,NSFontWeightMedium,PZInk(),NSMakeRect(63,328,402,22));
    p.inset=30;p.rules=@[@365];
    titleAt(p,@"Клиент агента может передать кадры провайдеру.",13,NSFontWeightRegular,
        PZSecondary(),NSMakeRect(29,380,428,22));
    titleAt(p,@"Prizma хранит последний кадр в памяти до 30 секунд.",13,NSFontWeightRegular,
        PZSecondary(),NSMakeRect(29,400,428,22));
    PZButton *no=PZAction(p,self,@selector(cancelOperation:),@"Отказать",nil,PZSecondaryAction);
    no.frame=NSMakeRect(30,449,149,38);no.keyEquivalent=@"\e";no.identifier=@"mcp.deny";
    PZButton *yes=PZAction(p,self,@selector(approve:),control?@"Разрешить управление":@"Разрешить просмотр",nil,PZPrimary);
    yes.frame=NSMakeRect(191,449,261,38);yes.keyEquivalent=@"";yes.identifier=@"mcp.approve";
    yes.accessibilityHelp=@"Подтвердите, только если код совпадает с запросом вашего агента.";
    self.initialFirstResponder=no;
    return self;
}
- (BOOL)canBecomeKeyWindow { return YES; }
- (void)cancelOperation:(id)sender { [self.sheetParent endSheet:self returnCode:NSModalResponseCancel]; }
- (void)approve:(NSButton *)sender {
    if (sender.window!=self || !self.sheetParent || self.sheetParent.attachedSheet!=self) return;
    [self.sheetParent endSheet:self returnCode:NSModalResponseOK];
}
@end

// One button with one large hit target; its complete bounds are excluded
// from the remote pointer surface, including the timer and mode.
@implementation PZStopButton {
    NSString *_caption,*_time;
    BOOL _waiting;
}
- (BOOL)isFlipped { return YES; }
- (void)updateMode:(NSString *)mode code:(NSString *)code remaining:(unsigned)seconds waiting:(BOOL)waiting {
    NSString *name=code.length?[NSString stringWithFormat:@"MCP  %@  ·  %@",code,mode]:
        [@"MCP  ·  " stringByAppendingString:mode];
    NSString *time=[NSString stringWithFormat:@"%02u:%02u",seconds/60,seconds%60];
    if ([_caption isEqual:name] && [_time isEqual:time] && _waiting==waiting) return;
    _caption=name;_time=time;_waiting=waiting;
    self.title=self.accessibilityLabel=[NSString stringWithFormat:@"%@ · %@ · %@ (Esc)",name,time,waiting?@"Отмена":@"Стоп"];
    self.needsDisplay=YES;
}
- (void)viewDidChangeEffectiveAppearance { [super viewDidChangeEffectiveAppearance];self.needsDisplay=YES; }
- (void)drawRect:(NSRect)dirty {
    CGFloat w=NSWidth(self.bounds),h=NSHeight(self.bounds);
    PZCard(self.bounds,h/2,PZPair(0xf6f8fe,0x242631));
    NSImage *icon=[NSImage imageWithSystemSymbolName:@"puzzlepiece.extension.fill" accessibilityDescription:nil];
    icon=[icon imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPaletteColors:@[PZAccent()]]];
    [icon drawInRect:NSMakeRect(17,round(h/2)-10,22,20) fromRect:NSZeroRect
        operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
    NSDictionary *attributes=@{NSFontAttributeName:[NSFont systemFontOfSize:14 weight:NSFontWeightSemibold],
        NSForegroundColorAttributeName:PZInk()};
    CGFloat x=w-(_waiting?150:137);
    [_caption drawInRect:NSMakeRect(48,h/2-9,x-117,21) withAttributes:attributes];
    [_time drawAtPoint:NSMakePoint(x-58,h/2-9) withAttributes:@{NSFontAttributeName:
        [NSFont monospacedDigitSystemFontOfSize:14 weight:NSFontWeightSemibold],NSForegroundColorAttributeName:PZSecondary()}];
    NSRect rect=NSMakeRect(x,10,w-x-12,h-20);
    NSColor *red=PZPair(0xb32235,0xffacb1);
    PZFill(rect,NSHeight(rect)/2,self.highlighted?PZPair(0xffced0,0x622e39):PZPair(0xffe9ea,0x492e37));
    if (_waiting) {
        NSImage *cross=[[NSImage imageWithSystemSymbolName:@"xmark" accessibilityDescription:nil]
            imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPaletteColors:@[red]]];
        [cross drawInRect:NSMakeRect(x+13,h/2-7,14,14) fromRect:NSZeroRect
            operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
    } else PZFill(NSMakeRect(x+15,h/2-5,10,10),2,red);
    [(_waiting?@"Отмена":@"Стоп") drawAtPoint:NSMakePoint(x+32,h/2-8.5) withAttributes:
        @{NSFontAttributeName:[NSFont systemFontOfSize:13.5 weight:NSFontWeightSemibold],NSForegroundColorAttributeName:red}];
    PZFill(NSMakeRect(w-56,h/2-9,34,18),5,[red colorWithAlphaComponent:.09]);
    [@"Esc" drawAtPoint:NSMakePoint(w-48,h/2-7) withAttributes:
        @{NSFontAttributeName:[NSFont systemFontOfSize:11 weight:NSFontWeightMedium],NSForegroundColorAttributeName:red}];
}
@end
