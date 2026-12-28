// SPDX-License-Identifier: GPL-3.0-or-later
// Route lookup, launch, input, video and time are simulated here.
    {
        RNPathWait wait={0};
        uint64_t origin=200000000,deadline=origin+90000000;
        assert(RNCheckReturnPath(&wait,RNPathUnknown,RNPathUnknown,origin)==RNRouteReady);
        assert(RNCheckReturnPath(&wait,RNPathLocal,RNPathTunnel,origin)==RNRouteReady);
        assert(RNCheckReturnPath(&wait,RNPathTunnel,RNPathLocal,origin)==RNRouteAbsent);
        assert(wait.deadline==deadline && !wait.stableAfter);
        assert(RNCheckReturnPath(&wait,RNPathTunnel,RNPathTunnel,origin+1)==RNRouteSettling);
        assert(RNCheckReturnPath(&wait,RNPathTunnel,RNPathTunnel,origin+350001)==RNRouteReady);
        assert(RNCheckReturnPath(&wait,RNPathTunnel,RNPathUnknown,origin+400000)==RNRouteAbsent);
        assert(RNCheckReturnPath(&wait,RNPathTunnel,RNPathTunnel,origin+500000)==RNRouteSettling);
        assert(RNCheckReturnPath(&wait,RNPathTunnel,RNPathTunnel,origin+600000)==RNRouteSettling);
        assert(RNCheckReturnPath(&wait,RNPathTunnel,RNPathLocal,deadline)==RNRouteExpired);

        NSString *host=[self deviceHost];
        testIntercept=YES;
        for (int scenario=0;scenario<4;scenario++) {
            testDestination=nil;
            testUnknown=YES;
            testTunnel=NO;
            _didConnect=_working=YES;
            _cancelled=NO;
            _retry=(RNReconnectState){0};
            _boundHost=[host copy];
            _boundPath=scenario==1 ? RNPathLocal : RNPathTunnel;
            assert([self queueRecovery] && _retry.tries==1 && _retryTimer.valid);
            _retryDue=1;
            [_retryTimer fire];
            assert(_returnPath.deadline && _retryTimer.valid && _recovering && !_screen.forwarding);
            assert([_status.stringValue containsString:scenario==1 ? @"Ждём сеть" : @"Ждём VPN"]);
            uint64_t expiry=_returnPath.deadline;
            for (int j=0;j<12;j++) [self refresh:nil];
            assert(!testDestination && _retry.tries==1 && _returnPath.deadline==expiry);
            if (scenario==0) {
                testUnknown=NO;
                [self advanceRecovery];
                assert(!testDestination && !_returnPath.stableAfter);
                testTunnel=YES;
                [self advanceRecovery];
                assert(_returnPath.stableAfter && !testDestination);
                testUnknown=YES;
                [self advanceRecovery];
                assert(!_returnPath.stableAfter && _returnPath.deadline==expiry);
                testUnknown=NO;
                [self advanceRecovery];
                _returnPath.stableAfter=1;
                [_retryTimer fire];
                assert([testDestination isEqual:host] && !_retryDue && _retry.tries==1);
                assert(!_returnWatch && !_retryTimer && !_screen.forwarding);
                [self finish:@"Готово"];
            } else if (scenario==1) {
                _returnPath.deadline=1;
                [self advanceRecovery];
                assert(!testDestination && [_status.stringValue containsString:@"Нет маршрута"]);
            } else if (scenario==2) {
                NSTimer *old=_retryTimer;
                [self disconnect:nil];
                [old fire]; [self advanceRecovery];
                assert(!testDestination && !old.valid && [_status.stringValue containsString:@"отменено"]);
            } else {
                _boundHost=@"10.0.0.234";
                [self advanceRecovery];
                assert(!testDestination && [_status.stringValue containsString:@"Адрес изменился"]);
            }
            assert(!_retryDue && !_retryTimer && !_returnWatch && !_returnPath.deadline);
            assert(!_working && !_recovering && !_screen.forwarding && !_boundHost);
            assert(_profiles.active==RNHome && [[self deviceHost] isEqual:host]);
        }
        testIntercept=testUnknown=testTunnel=NO;
        testDestination=nil;
        puts("Offline route hold, VPN flap, stable return, fixed host, timeout, cancel and stale timers OK");
    }
