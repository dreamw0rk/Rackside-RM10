// SPDX-License-Identifier: GPL-3.0-or-later
// AppKit siblings of the video. No overlays are composited into HDMI or MCP frames.
- (PZButton *)sessionIcon:(NSView *)view symbol:(NSString *)symbol label:(NSString *)name action:(SEL)action {
    PZButton *b=PZAction(view,self,action,@"",symbol,PZIcon);
    b.toolTip=b.accessibilityLabel=name;
    b.symbolSize=16;b.contentTintColor=PZSecondary();
    return b;
}
- (void)buildSessionChrome {
    _sessionTop=[PZSurface new];_bar=[PZSurface new];
    for (PZSurface *surface in @[_sessionTop,_bar]) {
        surface.outline=NO;surface.radius=0;surface.fill=PZPair(0xf8f9fb,0x24262b);
        [_container addSubview:surface];
    }
    PZSymbol(_sessionTop,@"display",14,PZSecondary()).frame=NSMakeRect(103,15,20,22);
    _sessionTitle=PZLabel(_sessionTop,@"",15,NSFontWeightSemibold,PZInk());
    _sessionSource=PZLabel(_sessionTop,@"RM10",13,NSFontWeightMedium,PZSecondary());
    _openStrip=[self sessionIcon:_sessionTop symbol:@"rectangle.topthird.inset.filled"
        label:@"Быстрая панель  ⌘J" action:@selector(toggleStrip:)];
    _manageSession=[self sessionIcon:_sessionTop symbol:@"slider.horizontal.3"
        label:@"Управление устройством  ⇧⌘U" action:@selector(device:)];
    _sessionFull=[self sessionIcon:_sessionTop symbol:@"arrow.up.left.and.arrow.down.right"
        label:@"На весь экран  ⌃⌘F" action:@selector(fullscreen:)];
    _openStats=[self sessionIcon:_bar symbol:@"chart.bar.fill" label:@"Панель сеанса  ⌘I" action:@selector(panel:)];
    _stats=PZLabel(_bar,@"",13,NSFontWeightMedium,PZInk());
    _stats.font=[NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightMedium];
    _copyButton=[self sessionIcon:_bar symbol:@"text.viewfinder" label:@"Скопировать текст с видео  ⇧⌘C"
        action:@selector(copyVideoText:)];
    _pasteButton=[self sessionIcon:_bar symbol:@"doc.on.clipboard" label:@"Ввести текст с Mac  ⇧⌘V"
        action:@selector(pasteFromMac:)];
    PZButton *lang=PZAction(_bar,self,@selector(changeLanguage:),@"EN",@"globe",PZPlain);
    lang.font=[NSFont systemFontOfSize:13 weight:NSFontWeightSemibold];lang.padding=7;
    _languageButton=lang;
    _agentButton=PZAction(_bar,self,@selector(agentAccess:),@"MCP",@"puzzlepiece.extension",PZPlain);
    _agentButton.padding=7;_agentButton.contentTintColor=PZAccent();
    _liveFPS=[[NSPopUpButton alloc] initWithFrame:NSMakeRect(0,0,102,32) pullsDown:NO];
    _liveFPS.accessibilityLabel=@"Лимит FPS на Mac";
    for (NSMenuItem *item in _fps.itemArray) {
        [_liveFPS addItemWithTitle:item.title];_liveFPS.lastItem.tag=item.tag;
    }
    _liveFPS.target=self;_liveFPS.action=@selector(optionsChanged:);
    _input=[NSButton checkboxWithTitle:@"Ввод" target:self action:@selector(input:)];
    _input.toolTip=@"Передавать клавиатуру и мышь  ⌘K";
    [_bar addSubview:_liveFPS];[_bar addSubview:_input];
    _stopButton=PZAction(_bar,self,@selector(disconnect:),@"Отключиться",nil,PZSecondaryAction);
    _stopButton.toolTip=@"Завершить сеанс  ⌘D";
    _stopButton.font=[NSFont systemFontOfSize:13 weight:NSFontWeightMedium];
}
- (void)syncAgentButton {
    BOOL active=_agent.state!=PZAgentOff;
    _agentButton.enabled=active || [self validateMenuItem:_agentItem];
    if (_agentButton.selected!=active) _agentButton.selected=active;
    _agentButton.accessibilityLabel=active?@"Остановить доступ MCP":@"Доступ агента (MCP)";
    _agentButton.toolTip=active?@"Остановить доступ агента  Esc":_agentItem.toolTip;
}
- (void)placeSessionChrome:(NSSize)size {
    CGFloat w=size.width;
    _sessionTop.frame=NSMakeRect(0,size.height-52,w,52);
    _bar.frame=NSMakeRect(0,0,w,56);
    NSString *address=_boundHost ?: _host.stringValue;
    PRConnection *pc=[_profiles connectionForHost:address];
    _sessionTitle.stringValue=pc.title ?: (address.length?address:@"Prizma");
    _sessionTitle.toolTip=address;
    _sessionSource.hidden=[_sessionTitle.stringValue isEqual:@"RM10"];
    CGFloat title=MIN(w-374,ceil(_sessionTitle.fittingSize.width)+3);
    _sessionTitle.frame=NSMakeRect(130,15,title,24);
    _sessionSource.frame=NSMakeRect(141+title,17,82,23);
    _openStrip.frame=NSMakeRect(w-142,9,36,34);
    _manageSession.frame=NSMakeRect(w-102,9,36,34);
    _sessionFull.frame=NSMakeRect(w-61,9,36,34);
    _openStats.frame=NSMakeRect(10,10,37,36);
    _stopButton.frame=NSMakeRect(w-151,11,133,34);
    _input.frame=NSMakeRect(w-224,15,65,26);
    _liveFPS.frame=NSMakeRect(w-336,12,102,32);
    _agentButton.frame=NSMakeRect(w-426,11,79,34);
    _languageButton.frame=NSMakeRect(w-506,11,75,34);
    _pasteButton.frame=NSMakeRect(w-547,11,37,34);
    _copyButton.frame=NSMakeRect(w-587,11,37,34);
    _stats.frame=NSMakeRect(49,18,w-644,22);
    [self syncAgentButton];
}
