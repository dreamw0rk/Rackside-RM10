// SPDX-License-Identifier: GPL-3.0-or-later
// Included by the macOS controller only. No saved "allow" preference.
- (void)installAgentControls {
    _agentBadge=[[PZStopButton alloc] initWithFrame:NSZeroRect];
    _agentBadge.bordered=NO;
    _agentBadge.target=self;_agentBadge.action=@selector(agentAccess:);
    _agentBadge.refusesFirstResponder=YES;
    _agentBadge.hidden=YES;
    _agentBadge.toolTip=@"Завершить доступ MCP и отпустить кнопки. Сеанс KVM продолжится.";
    [_container addSubview:_agentBadge];
    for (NSString *event in @[NSWindowWillMiniaturizeNotification,NSWindowWillCloseNotification])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(stopAgent:) name:event object:_window];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(stopAgent:)
        name:NSApplicationDidHideNotification object:NSApp];
    __weak App *weak=self;
    NSEventMask input=NSEventMaskKeyDown|NSEventMaskFlagsChanged|NSEventMaskLeftMouseDown|
        NSEventMaskRightMouseDown|NSEventMaskOtherMouseDown|NSEventMaskScrollWheel;
    _agentMonitor=[NSEvent addLocalMonitorForEventsMatchingMask:input handler:^NSEvent *(NSEvent *event) {
        App *app=weak;
        if (!app || !app->_agent) return event;
        if (event.window==app->_preferences.window && event.window && event.type==NSEventTypeKeyDown && event.keyCode==53) {
            [app->_agent stop];
            return nil;
        }
        if (event.window!=app->_window) return event;
        return [app interceptForAgent:event] ? nil : event;
    }];
}
- (BOOL)interceptForAgent:(NSEvent *)event {
    if (!_agent) return NO;
    if (event.type==NSEventTypeKeyDown && event.keyCode==53) {
        [_agent stop];
        return YES;
    }
    if (_agent.state!=PZAgentControl) return NO;
    // Command is owned by macOS. Allow the system to switch apps without
    // synthesizing any remote modifiers or treating Command-up as a click.
    if (event.type==NSEventTypeFlagsChanged && (event.keyCode==54 || event.keyCode==55)) {
        [_agent pause];
        return YES;
    }
    // Never pass through the first takeover click or keystroke. In
    // particular it might otherwise hit a new target during an agent drag.
    BOOL key=event.type==NSEventTypeKeyDown || event.type==NSEventTypeFlagsChanged;
    BOOL overVideo=key || NSPointInRect([_screen convertPoint:event.locationInWindow fromView:nil],_screen.bounds);
    BOOL onAgentButton=!key && !_bar.hidden &&
        NSPointInRect([_agentButton convertPoint:event.locationInWindow fromView:nil],_agentButton.bounds);
    [_agent stop];
    return overVideo || onAgentButton;
}
- (void)stopAgent:(id)sender { [_agent stop]; }
- (void)agentStatusChanged {
    BOOL visible=_agent.state!=PZAgentOff;
    if (_screen.agentHasPointer && _agent.state!=PZAgentControl) {
        [self layoutUncertain];
    }
    _screen.agentHasPointer=_agent.state==PZAgentControl;
    BOOL show=visible && _agent.state!=PZAgentPending;
    BOOL layout=_agentBadge.hidden==show;
    _agentBadge.hidden=!show;
    if (!visible) {
        _agent=nil;
        _agentItem.title=@"Доступ агента (MCP)…";
        if (_agentSheet && _window.attachedSheet==_agentSheet)
            [_window endSheet:_agentSheet returnCode:NSModalResponseCancel];
        _agentSheet=nil;
    } else {
        NSString *mode=_agent.paused ? @"Пауза" : _agent.state==PZAgentWaiting ? @"Ожидание запроса" :
            _agent.state==PZAgentPending ? @"Нужно согласие" :
            _agent.state==PZAgentControl ? @"Управление" : @"Просмотр";
        _agentItem.title=@"Остановить доступ MCP";
        [_agentBadge updateMode:mode code:_agent.code remaining:_agent.secondsLeft waiting:_agent.state==PZAgentWaiting];
    }
    [self syncAgentButton];
    if (_preferences.window.visible) [self syncPreferences];
    [self updateMouseDelivery];
    if (layout) [self layout];
}
- (void)askAgent:(NSString *)code control:(BOOL)control decide:(void (^)(BOOL))decide {
    if (!_inSession || !_transportReady || _window.attachedSheet || NSApp.modalWindow ||
        _quitting || _sleeping || _management || _capture || _screen.typing) { decide(NO);return; }
    [_screen releaseAll];
    PRConnection *pc=[_profiles connectionForHost:_boundHost ?: _host.stringValue];
    NSString *host=pc.title ?: _boundHost ?: _host.stringValue;
    PZGrantPanel *sheet=[[PZGrantPanel alloc] initWithHost:host code:code control:control];
    if (!sheet) { decide(NO);return; }
    _agentSheet=sheet;
    __weak App *weak=self;
    __weak PZAgentSession *request=_agent;
    __weak PZGrantPanel *presented=sheet;
    [_window beginSheet:sheet completionHandler:^(NSModalResponse choice) {
        App *app=weak;
        if (!app || !request || !presented || app->_agent!=request || app->_agentSheet!=presented) return;
        app->_agentSheet=nil;
        [app->_window makeFirstResponder:app->_screen];
        decide(choice==NSModalResponseOK && app->_inSession && app->_transportReady &&
            !app->_quitting && !app->_sleeping && !app->_screenAsleep && !app->_sessionInactive);
    }];
    if (!NSApp.active) [NSApp requestUserAttention:NSInformationalRequest];
}
- (void)agentAccess:(id)sender {
    if (_agent) { [_agent stop];return; }
    if (!_transportReady || !_video || !_inSession || _management || _capture || _sessionInactive || _screenAsleep ||
        _transitioning || _sleeping || _quitting || _screen.typing || NSApp.modalWindow ||
        _window.attachedSheet || atomic_load(&stopping)) return;
    if (_stripVisible) [self showStrip:NO pinned:NO];
    if (_showHUD) [self panel:nil];
    if (_lensOn) [self toggleLens:nil];
    [_screen releaseAll];
    [_window makeFirstResponder:_screen];
    __weak App *weak=self;
    __weak Video *original=_video;
    _agent=[[PZAgentSession alloc] initWithScreen:_screen video:_video];
    _agent.foreground=^BOOL{
        App *app=weak;
        return app && original && app->_video==original && app->_transportReady && app->_inSession &&
            !app->_capture && !app->_management && !app->_sleeping && !app->_quitting && !app->_transitioning &&
            !app->_displaySuspended && !app->_screenAsleep && !app->_sessionInactive && app->_window.isOnActiveSpace &&
            !app->_window.attachedSheet && !NSApp.modalWindow && !app->_screen.typing &&
            NSApp.active && app->_window.keyWindow && app->_window.firstResponder==app->_screen &&
            (app->_window.occlusionState&NSWindowOcclusionStateVisible)!=0;
    };
    _agent.changed=^{ [weak agentStatusChanged]; };
    _agent.ask=^(NSString *code,BOOL control,void (^decide)(BOOL)){ [weak askAgent:code control:control decide:decide]; };
    if (![_agent arm]) {
        _agent=nil;
        [_screen showBriefStatus:@"MCP недоступен. Проверьте другое окно Prizma."];
    }
}
