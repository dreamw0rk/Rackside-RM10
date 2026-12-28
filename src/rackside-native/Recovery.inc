// SPDX-License-Identifier: GPL-3.0-or-later
// Included by the Mac controller. All access, including route notifications,
// is serialized by the main run loop. A short timer avoids waiting for the
// next statistics refresh. Refresh remains a fallback if events were missed.
- (void)clearRecoveryWait {
    [_retryTimer invalidate];
    _retryTimer=nil;
    if (_returnWatch) dispatch_source_cancel(_returnWatch);
    _returnWatch=nil;
    _returnPath=(RNPathWait){0};
}
- (void)checkRecoveryAt:(uint64_t)time {
    [_retryTimer invalidate];
    _retryTimer=nil;
    if (!_retryDue || !_recovering || _sleeping || _quitting || _cancelled) return;
    uint64_t now=nowUS();
    NSTimeInterval delay=time>now ? (time-now)/1e6 : .001;
    __weak App *owner=self;
    _retryTimer=[NSTimer timerWithTimeInterval:delay repeats:NO block:^(NSTimer *timer) {
        App *app=owner;
        if (!app || app->_retryTimer!=timer) return;
        app->_retryTimer=nil;
        [app advanceRecovery];
    }];
    [NSRunLoop.mainRunLoop addTimer:_retryTimer forMode:NSRunLoopCommonModes];
}
- (void)advanceRecovery {
    if (!_retryDue || !_recovering || _sleeping || _quitting || _cancelled) return;
    uint64_t now=nowUS();
    if (now<_retryDue) { [self checkRecoveryAt:_retryDue]; return; }
    if (_quickTracking || NSApp.modalWindow || _window.attachedSheet) {
        [self checkRecoveryAt:now+250000]; return;
    }
    NSString *host=[self deviceHost];
    if (_boundHost && ![_boundHost isEqual:host]) {
        [self finish:@"Адрес изменился. Выберите нужное подключение."];
        return;
    }
    NSString *interface=nil;
    RNPathKind path=RNPathForHost(host,&interface);
    RNPathResult step=RNCheckReturnPath(&_returnPath,_boundPath,path,now);
    if (step==RNRouteExpired) {
        [self finish:_boundPath==RNPathTunnel ?
            @"VPN не восстановился. Подключите VPN и повторите попытку." :
            @"Нет маршрута к RM10. Проверьте сеть и подключитесь снова."];
        return;
    }
    if (step!=RNRouteReady) {
        if (!_returnWatch) {
            __weak App *owner=self;
            _returnWatch=RNWatchPaths(^{
                App *app=owner;
                if (app && app->_returnWatch && app->_returnPath.deadline)
                    [app advanceRecovery];
            });
        }
        [self recoveryStatus];
        uint64_t check=_returnPath.stableAfter ?: now+1000000;
        [self checkRecoveryAt:MIN(check,_returnPath.deadline)];
        return;
    }
    [self clearRecoveryWait];
    _retryDue=0;
    _working=NO;
    [self connect:nil];
}
- (void)showRestoredVideo {
    if (!_awaitingVideo || !_transportReady || _management || _capture || _sleeping || _screenAsleep || _sessionInactive ||
        ![_video hasRecentPresentation]) return;
    _awaitingVideo=NO;
    _window.title=@"Prizma   ·   Видео восстановлено   ·   ⌘K для включения ввода";
    [_screen showBriefStatus:@"Видео восстановлено   ·   ⌘K для ввода"];
    if (_window.keyWindow && !_window.attachedSheet && !NSApp.modalWindow && !_transitioning)
        [_window makeFirstResponder:_screen];
}
