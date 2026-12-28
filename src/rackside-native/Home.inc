// SPDX-License-Identifier: GPL-3.0-or-later
// Included by App. The compact and expanded views share the same controls,
// selection and first responder. Disclosing settings never starts a stream.
- (NSMenuItem *)pacingChoice:(NSInteger)value {
    if (value<RNBaseline || value>RNCatchUp120) return nil;
    return [_pacingMenu itemWithTag:value] ?: [_labPacing itemWithTag:value];
}
- (void)buildPacing:(NSMenu *)parent {
    _pacingMenu=[[NSMenu alloc] initWithTitle:@"Показ кадров"];
    [parent addItemWithTitle:_pacingMenu.title action:nil keyEquivalent:@""].submenu=_pacingMenu;
    _labPacing=[[NSMenu alloc] initWithTitle:@"Экспериментальные режимы"];
    NSArray *everyday=@[@(RNImmediate),@(RNCatchUp120),@(RNReserve),@(RNStable60)];
    NSArray *lab=@[@(RNPredict),@(RNSurface),@(RNDisplayLinkSync),@(RNDisplayLink),@(RNAdaptive),@(RNBaseline)];
    NSDictionary *names=@{@(RNImmediate):@"Сразу",@(RNCatchUp120):@"Догонять поток после пауз · 120 FPS",
        @(RNReserve):@"Резервный буфер · 60/120 FPS",@(RNStable60):@"Ровный показ · 60 FPS",
        @(RNPredict):@"Прогноз Metal",@(RNSurface):@"Отдельная поверхность Metal",@(RNDisplayLinkSync):@"Display Link + VSync",
        @(RNDisplayLink):@"Display Link",@(RNAdaptive):@"Адаптивный",@(RNBaseline):@"Базовый"};
    for (NSNumber *number in [everyday arrayByAddingObjectsFromArray:lab]) {
        NSMenu *group=[everyday containsObject:number] ? _pacingMenu : _labPacing;
        NSMenuItem *item=[group addItemWithTitle:names[number] action:@selector(selectPacing:) keyEquivalent:@""];
        item.target=self;
        item.tag=number.integerValue;
        if (item.tag==RNCatchUp120)
            item.toolTip=@"При 120 FPS помогает перейти к свежему кадру после паузы. Может пропустить промежуточные изображения.";
        if (item.tag==RNStable60)
            item.toolTip=@"Синхронизирует показ при 60 FPS. На других частотах работает резервный буфер.";
        if (item.tag==RNReserve)
            item.toolTip=@"Временно добавляет третий буфер при долгом ожидании поверхности Metal.";
        if (item.tag==RNImmediate)
            item.toolTip=@"Передавать кадр на экран сразу после декодирования.";
    }
    [_pacingMenu addItem:NSMenuItem.separatorItem];
    [_pacingMenu addItemWithTitle:_labPacing.title action:nil keyEquivalent:@""].submenu=_labPacing;
}
- (void)refreshPacingPicker {
    if (!_pacingPicker) return;
    [_pacingPicker removeAllItems];
    for (NSMenuItem *choice in _pacingMenu.itemArray) {
        if (choice.action!=@selector(selectPacing:)) continue;
        [_pacingPicker addItemWithTitle:choice.tag==RNCatchUp120?@"Догонять после пауз · 120 FPS":choice.title];
        _pacingPicker.lastItem.tag=choice.tag;
    }
    NSMenuItem *current=[self pacingChoice:_mode];
    if (current.menu==_labPacing) {
        [_pacingPicker addItemWithTitle:current.title];
        _pacingPicker.lastItem.tag=_mode;
    }
    [_pacingPicker selectItemWithTag:_mode];
    _pacingPicker.toolTip=current.toolTip ?: @"Дополнительные режимы доступны в меню «Prizma → Показ кадров».";
}
- (void)pickPacing:(NSPopUpButton *)sender {
    if (sender!=_pacingPicker || _working || _recovering) return;
    NSMenuItem *choice=[self pacingChoice:sender.selectedTag];
    if (choice) [self selectPacing:choice];
}
- (void)syncHome {
    if (!_compactSummary) return;
    NSString *rule=[self pacingChoice:_mode].title ?: @"Сразу";
    if (_mode==RNCatchUp120) rule=RNDisplayFPS(_fps.selectedTag)==120 ? @"Догоняющий режим" : @"Резервный буфер";
    if (_mode==RNReserve || (_mode==RNStable60 && RNDisplayFPS(_fps.selectedTag)!=60)) rule=@"Резервный буфер";
    if (_mode==RNStable60 && RNDisplayFPS(_fps.selectedTag)==60) rule=@"Ровный показ";
    _compactSummary.stringValue=[NSString stringWithFormat:@"%u FPS   ·   %u Мбит/с   ·   %@",
        RNDisplayFPS(_fps.selectedTag),RNMbps(_bitrate.selectedTag),rule];
    _compactSummary.toolTip=_compactSummary.stringValue;
    _optionsButton.accessibilityLabel=_optionsExpanded ? @"Скрыть параметры подключения" : @"Показать параметры подключения";
    _optionsButton.trailing=_optionsExpanded?@"chevron.down":@"chevron.right";
    _optionsButton.needsDisplay=YES;
    _videoOptions.hidden=_hint.hidden=!_optionsExpanded;
    _compactSummary.hidden=_optionsExpanded;
}
- (void)toggleHomeOptions:(id)sender {
    if (_working || _management || _inSession || _recovering) return;
    _optionsExpanded=!_optionsExpanded;
    [self syncHome];
    [self layout];
}
- (void)toggleSidebar:(id)sender {
    if (_inSession || _management || _capture) return;
    if (![_window makeFirstResponder:nil]) return;
    _sidebarCollapsed=!_sidebarCollapsed;
    [self layout];
}
- (void)showProfiles:(NSButton *)sender {
    if (![self canChangeProfile] || ![_window makeFirstResponder:nil]) return;
    [_profileMenu popUpMenuPositioningItem:nil atLocation:NSMakePoint(0,NSHeight(sender.bounds)+4) inView:sender];
}
- (void)homeToggle:(NSButton *)sender {
    NSSwitch *control=sender==_viewLabel?_viewOnly:_fullscreen;
    if (!control.enabled || _working || _inSession) return;
    control.state=control.state ? NSControlStateValueOff:NSControlStateValueOn;
    [control sendAction:control.action to:control.target];
}
- (void)homeNetwork {
    NSString *name=[_profilePicker labelForSegment:_profiles.active] ?: @"";
    _profileButton.title=name;
    _profileButton.glyph=_profiles.active==RNExternal?@"display.2":_profiles.active==RNVPN?@"lock.shield":@"house";
    _profileButton.toolTip=[_subtitle.stringValue stringByAppendingString:@"\nВыбрать профиль или включить автовыбор"];
    _profileButton.accessibilityLabel=[@"Профиль · " stringByAppendingString:_subtitle.stringValue];
    BOOL local=_automatic.state && [_autoReason hasPrefix:@"Локальная сеть"];
    BOOL tunnel=_automatic.state && [_autoReason hasPrefix:@"Туннель"];
    NSString *route=local ? @"Локальная сеть":tunnel ? @"VPN":
        _profiles.active==RNExternal?@"Внешний дисплей":@"H.265 на Mac";
    _routeName.stringValue=route;
    _routeName.toolTip=_networkMark.toolTip=_subtitle.stringValue;
    NSString *icon=tunnel?@"lock.shield":local?PZNetworkIcon(_autoReason):_profiles.active==RNExternal?@"display.2":@"video";
    _networkMark.image=[NSImage imageWithSystemSymbolName:icon accessibilityDescription:nil];
    _profileButton.needsDisplay=YES;
}
- (void)makeHome {
    _home=[[PZSurface alloc] initWithFrame:_container.bounds];
    _home.outline=NO;_home.radius=0;
    [_container addSubview:_home];
    _monitor=[PZMonitorView new];_monitor.accessibilityElement=NO;
    [_home addSubview:_monitor];
    _heading=PZLabel(_home,@"Prizma",30,NSFontWeightBold,PZInk());
    _heading.alignment=NSTextAlignmentCenter;
    _heading.accessibilityRole=NSAccessibilityHeadingRole;
    _subtitle=PZLabel(_home,@"",12,NSFontWeightRegular,PZSecondary());
    _subtitle.alignment=NSTextAlignmentCenter;
    _routeName=PZLabel(_home,@"",14,NSFontWeightRegular,PZSecondary());
    _networkMark=PZSymbol(_home,@"network",12,PZSecondary());
    _dot=PZLabel(_home,@"·",16,NSFontWeightMedium,PZSecondary());
    _dot.accessibilityElement=NO;_dot.alignment=NSTextAlignmentCenter;
    _profileButton=PZAction(_home,self,@selector(showProfiles:),@"Дома",@"house",PZPlain);
    _profileButton.trailing=@"chevron.down";
    _toolbarGroup=[PZSurface new];_toolbarGroup.radius=17;
    _toolbarGroup.fill=PZPair(0xffffff,0x33353c);
    [_home addSubview:_toolbarGroup];
    _favorite=PZAction(_toolbarGroup,self,@selector(changeConnection:),@"",@"star",PZIcon);
    _editConnection=PZAction(_toolbarGroup,self,@selector(changeConnection:),@"",@"square.and.pencil",PZIcon);
    _editConnection.toolTip=_editConnection.accessibilityLabel=@"Изменить подключение";
    _editConnection.contentTintColor=PZInk();
    _favorite.frame=NSMakeRect(1,0,42,34);
    _editConnection.frame=NSMakeRect(44,0,42,34);
    NSBox *divider=[NSBox new];divider.boxType=NSBoxSeparator;
    divider.frame=NSMakeRect(43,9,1,16);[_toolbarGroup addSubview:divider];
    _saveConnection=PZAction(_home,self,@selector(addConnection:),@"Сохранить…",nil,PZCompact);
    _saveConnection.toolTip=@"Сохранить адрес и задать название";
    _host=[[PZAddressField alloc] initWithFrame:NSZeroRect];
    _host.delegate=self;
    _host.placeholderString=@"IPv4-адрес RM10";
    _host.accessibilityLabel=@"Адрес RM10";
    _host.toolTip=@"Изменить IPv4-адрес RM10";
    _host.bordered=NO;_host.bezeled=NO;_host.drawsBackground=NO;
    _host.font=[NSFont monospacedDigitSystemFontOfSize:14 weight:NSFontWeightMedium];
    _host.textColor=PZSecondary();
    _host.alignment=NSTextAlignmentRight;
    _host.cell.usesSingleLineMode=YES;
    _host.target=self; _host.action=@selector(connect:);
    [(NSTextFieldCell *)_host.cell setSendsActionOnEndEditing:NO];
    [_home addSubview:_host];
    _verify=PZAction(_home,self,@selector(verify:),@"Проверить",@"antenna.radiowaves.left.and.right",PZSecondaryAction);
    _verify.toolTip=@"Проверить сопряжение и доступность RM10 без запуска видео";
    _start=PZAction(_home,self,@selector(connect:),@"Подключиться",nil,PZPrimary);
    _start.keyEquivalent=@"\r";
    _optionsHeading=PZLabel(_home,@"Настройки сеанса",15,NSFontWeightSemibold,PZInk());
    _card=[PZSurface new];_card.splitLastRow=YES;
    [_home addSubview:_card];
    _optionsButton=PZAction(_card,self,@selector(toggleHomeOptions:),@"Параметры видео",@"slider.horizontal.3",PZRow);
    _optionsButton.padding=17;
    _compactSummary=[[PZReadout alloc] initWithFrame:NSZeroRect];
    _compactSummary.editable=NO;_compactSummary.bordered=NO;_compactSummary.drawsBackground=NO;
    _compactSummary.font=[NSFont monospacedDigitSystemFontOfSize:13 weight:NSFontWeightRegular];
    _compactSummary.alignment=NSTextAlignmentRight;_compactSummary.textColor=PZSecondary();
    _compactSummary.maximumNumberOfLines=1;_compactSummary.lineBreakMode=NSLineBreakByTruncatingTail;
    [_card addSubview:_compactSummary];
    _displayButton=PZAction(_card,self,@selector(showDisplayMenu:),@"Текущий дисплей",@"display",PZRow);
    _displayButton.leadingLabel=@"Дисплей";_displayButton.trailing=@"chevron.up.chevron.down";_displayButton.padding=17;
    _displayButton.accessibilityLabel=@"Дисплей для сеанса";
    _viewLabel=PZAction(_card,self,@selector(homeToggle:),@"Только просмотр",@"eye",PZRow);
    _fullLabel=PZAction(_card,self,@selector(homeToggle:),@"На весь экран",@"arrow.up.left.and.arrow.down.right",PZRow);
    _viewLabel.padding=_fullLabel.padding=17;
    _viewLabel.accessibilityElement=_fullLabel.accessibilityElement=NO;
    _viewLabel.refusesFirstResponder=_fullLabel.refusesFirstResponder=YES;
    _viewOnly=[NSSwitch new];_fullscreen=[NSSwitch new];
    _viewOnly.controlSize=_fullscreen.controlSize=NSControlSizeSmall;
    _viewOnly.target=_fullscreen.target=self;
    _viewOnly.action=@selector(input:);_fullscreen.action=@selector(optionsChanged:);
    _viewOnly.accessibilityLabel=_viewLabel.title;_fullscreen.accessibilityLabel=_fullLabel.title;
    _viewOnly.toolTip=_viewLabel.toolTip=@"Не передавать мышь и клавиши на RM10";
    _fullscreen.toolTip=_fullLabel.toolTip=@"Открывать сеанс на весь экран";
    [_card addSubview:_viewOnly];[_card addSubview:_fullscreen];
    _videoOptions=[PZSurface new];_videoOptions.outline=NO;_videoOptions.radius=0;
    _videoOptions.fill=NSColor.clearColor;
    [_card addSubview:_videoOptions];
    NSView *body=_videoOptions;
    _preset=[self popup:body label:@"Качество" y:0 symbol:@"slider.horizontal.3" titles:PZPresetNames() tags:PZPresetTags()];
    [_preset itemAtIndex:0].enabled=NO;_preset.autoenablesItems=NO;
    _preset.toolTip=@"Запрос HEVC до 150 Мбит/с. Фактическая скорость зависит от прошивки, изображения и сети.";
    _fps=[self popup:body label:@"Показ на Mac" y:1 symbol:@"speedometer" titles:@[@"120 FPS",@"60 FPS",@"30 FPS",@"20 FPS",@"15 FPS"] tags:@[@120,@60,@30,@20,@15]];
    _fps.toolTip=@"Лимит показа на Mac. На Prizma OS 120 FPS запрашивает 1080p120 при профиле HDMI fhd120.";
    _bitrate=[self popup:body label:@"Битрейт H.265" y:2 symbol:@"waveform.path.ecg" titles:@[@"150 Мбит/с",@"120 Мбит/с",@"100 Мбит/с",@"80 Мбит/с",@"60 Мбит/с",@"50 Мбит/с",@"40 Мбит/с",@"30 Мбит/с",@"25 Мбит/с",@"20 Мбит/с",@"10 Мбит/с"] tags:@[@150,@120,@100,@80,@60,@50,@40,@30,@25,@20,@10]];
    _bitrate.toolTip=@"Запрос к серверу при подключении. Фактический поток зависит от изображения и ограничений RM10.";
    _pacingPicker=[self popup:body label:@"Показ кадров" y:3 symbol:@"rectangle.stack" titles:@[@"Сразу"] tags:@[@(RNImmediate)]];
    _pacingPicker.action=@selector(pickPacing:);
    _hint=PZLabel(_home,@"",12,NSFontWeightRegular,PZSecondary());_hint.alignment=NSTextAlignmentCenter;
    _status=label(RNSessionTip,13,NSFontWeightRegular,PZSecondary());
    [_home addSubview:_status];
}


- (void)placeHome:(NSSize)size sidebar:(CGFloat)side {
    CGFloat w=round(size.width-side),h=size.height,cx=round(w/2);
    _home.frame=NSMakeRect(side,0,w,h);
    BOOL expanded=_optionsExpanded;
    CGFloat top=MIN(80,MAX(34,round(w*.05)));
    _toolbarGroup.frame=NSMakeRect(w-top-87,27,87,34);
    _saveConnection.frame=NSMakeRect(w-top-122,27,122,34);
    CGFloat begin=side?top-8:118;
    BOOL showSegments=expanded && (w-top-begin-147>=423);
    _automatic.hidden=_profilePicker.hidden=!showSegments;
    _profileButton.hidden=showSegments;
    CGFloat choice=MIN(502,w-top-begin-138);
    _automatic.frame=NSMakeRect(begin,29,74,30);
    _profilePicker.frame=NSMakeRect(begin+75,27,MAX(0,choice-76),34);
    _profileButton.frame=NSMakeRect(begin,27,ceil([_profileButton.title sizeWithAttributes:
        @{NSFontAttributeName:_profileButton.font}].width)+78,34);

    // Keep the action group visible at the minimum size. Extra room is
    // distributed above and below instead of stretching the form.
    CGFloat usable=MIN(h,790),base=round((h-usable)/2);
    CGFloat u=MIN(1,MAX(0,(usable-536)/160));
    CGFloat cw=MIN(572,w-40),x=round(cx-cw/2);
    CGFloat row=expanded ? round(37+7*u) : round(45+9*u);
    CGFloat details=expanded ? round(34+6*u):0;
    CGFloat groupHeight=row*3+details*4;
    CGFloat cardY=base+usable-(expanded?74:56)-groupHeight;
    _card.frame=NSMakeRect(x,cardY,cw,groupHeight);
    _card.rules=expanded ? @[@(row),@(row+details*4),@(row*2+details*4)] : @[@(row),@(row*2)];
    _optionsHeading.hidden=expanded;
    _optionsHeading.frame=NSMakeRect(x,cardY-32,cw,23);
    _optionsButton.frame=NSMakeRect(0,0,cw,row);
    CGFloat summaryX=MIN(194,cw-358);
    _compactSummary.font=[NSFont monospacedDigitSystemFontOfSize:cw<550?12.5:13 weight:NSFontWeightRegular];
    _compactSummary.frame=NSMakeRect(summaryX,round(row/2)-9,cw-summaryX-39,20);
    _videoOptions.frame=NSMakeRect(0,row,cw,details*4);
    if (expanded) {
        _videoOptions.rules=@[@(details),@(2*details),@(3*details)];
        CGFloat valueWidth=MIN(305,cw-201);
        NSArray *pickers=@[_preset,_fps,_bitrate,_pacingPicker];
        for (NSInteger i=0;i<4;i++) {
            CGFloat mid=details*(i+.5);
            _settingIcons[i].frame=NSMakeRect(16,round(mid-11),22,22);
            _settingNames[i].frame=NSMakeRect(46,round(mid-9),cw-valueWidth-72,20);
            [pickers[i] setFrame:NSMakeRect(cw-valueWidth-15,round(mid)-16,valueWidth,32)];
        }
    }
    CGFloat dy=row+details*4,half=round(cw/2);
    _displayButton.frame=NSMakeRect(0,dy,cw,row);
    _viewLabel.frame=NSMakeRect(0,dy+row,half-61,row);
    _fullLabel.frame=NSMakeRect(half,dy+row,cw-half-61,row);
    [_viewOnly sizeToFit];[_fullscreen sizeToFit];
    NSSize sw=_viewOnly.frame.size;
    CGFloat switchY=round(dy+row*1.5-sw.height/2);
    [_viewOnly setFrameOrigin:NSMakePoint(half-20-sw.width,switchY)];
    [_fullscreen setFrameOrigin:NSMakePoint(cw-19-sw.width,switchY)];
    _hint.frame=NSMakeRect(x-10,cardY+groupHeight+9,cw+20,18);
    _status.frame=NSMakeRect(12,cardY+groupHeight+(expanded?31:10),w-24,38);

    CGFloat actionY,titleY,detailY;
    BOOL small=expanded && usable<610;
    if (expanded) {
        actionY=cardY-35-round(12*u);
        titleY=round((actionY+base+39)/2)-18;
        detailY=titleY+29;
        CGFloat mw=small?80:115;
        CGFloat tx=cx-(small?144:167);
        _monitor.small=YES;
        _monitor.frame=NSMakeRect(tx,round((titleY+detailY)/2-mw*.37),mw,round(mw*.74));
        _heading.alignment=NSTextAlignmentLeft;
        _heading.frame=NSMakeRect(tx+mw+15,titleY-15,NSMinX(_card.frame)+cw-(tx+mw+15),32);
        _host.frame=NSMakeRect(tx+mw+15,detailY-10,173,21);
        _host.alignment=NSTextAlignmentLeft;
        _subtitle.hidden=usable<655;
        _subtitle.alignment=NSTextAlignmentLeft;
        _subtitle.frame=NSMakeRect(tx+mw+15,detailY+16,x+cw-(tx+mw+15),19);
        _heading.font=[NSFont systemFontOfSize:small?21:23 weight:NSFontWeightBold];
    } else {
        actionY=cardY-78-round(18*u);
        detailY=actionY-46-round(13*u);
        titleY=detailY-32-round(4*u);
        CGFloat topY=base+65;
        CGFloat monitorH=MIN(205,titleY-24-topY);
        _monitor.small=NO;
        _monitor.frame=NSMakeRect(cx-196,round((topY+titleY-24-monitorH)/2),392,monitorH);
        _heading.font=[NSFont systemFontOfSize:26+4*u weight:NSFontWeightBold];
        _heading.alignment=NSTextAlignmentCenter;
        _heading.frame=NSMakeRect(x,titleY-18,cw,38);
        _subtitle.hidden=YES;
        _host.frame=NSMakeRect(cx-176,detailY-10,155,21);
        _host.alignment=NSTextAlignmentRight;
    }
    _networkMark.hidden=_dot.hidden=_routeName.hidden=expanded;
    _dot.frame=NSMakeRect(cx-18,detailY-10,18,21);
    _networkMark.frame=NSMakeRect(cx+5,detailY-11,20,22);
    _routeName.frame=NSMakeRect(cx+28,detailY-10,MIN(218,cx-34),22);
    CGFloat buttonH=small?36:42;
    _verify.frame=NSMakeRect(cx-170,actionY-buttonH/2,141,buttonH);
    _start.frame=NSMakeRect(cx-17,actionY-buttonH/2,187,buttonH);
}
