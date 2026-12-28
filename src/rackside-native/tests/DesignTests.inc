// SPDX-License-Identifier: GPL-3.0-or-later
// Only the test window, user-defaults suite and generated wallpaper are used.
    {
        assert([_window isKindOfClass:PZFixtureWindow.class]);
        assert(!_sidebarCollapsed && !_agent && !testDestination);
        NSSize before=_window.contentView.bounds.size;
        snapshotWorkspace(_window,51,YES);
        [_sidebarButton performClick:nil];
        assert(_sidebar.hidden && !_home.hidden && NSWidth(_home.frame)==before.width);
        snapshotWorkspace(_window,52,NO);
        [self toggleSidebar:nil];
        NSArray *sizes=@[[NSValue valueWithSize:NSMakeSize(780,536)],[NSValue valueWithSize:NSMakeSize(835,598)],
                         [NSValue valueWithSize:NSMakeSize(928,640)],[NSValue valueWithSize:NSMakeSize(1280,850)],
                         [NSValue valueWithSize:before]];
        for (NSValue *item in sizes) {
            [_window setContentSize:item.sizeValue];
            [self layout];
            for (int expanded=0;expanded<2;expanded++) {
                [_window.contentView layoutSubtreeIfNeeded];
                assert(!_sidebar.hidden && _optionsExpanded==expanded);
                assert(!NSIntersectsRect(_home.frame,_sidebar.frame));
                assert(NSContainsRect(_home.bounds,_card.frame) && NSContainsRect(_home.bounds,_host.frame));
                assert(NSContainsRect(_home.bounds,_start.frame) && NSContainsRect(_home.bounds,_verify.frame));
                assert(NSMaxY(_start.frame)<NSMinY(_card.frame));
                assert(!NSIntersectsRect(_monitor.frame,_heading.frame));
                assert(NSMaxY(_host.frame)<NSMinY(_start.frame));
                assert(NSContainsRect(_card.bounds,_fullscreen.frame) && NSContainsRect(_card.bounds,_viewOnly.frame));
                if (!_subtitle.hidden) assert(!NSIntersectsRect(_monitor.frame,_subtitle.frame));
                if (!_compactSummary.hidden) assert(_compactSummary.fittingSize.width<=NSWidth(_compactSummary.frame));
                if (expanded) {
                    assert(!_videoOptions.hidden && NSContainsRect(_videoOptions.bounds,_pacingPicker.frame));
                    assert(!NSIntersectsRect(_displayButton.frame,_videoOptions.frame));
                }
                if (item.sizeValue.width==780) snapshotWorkspace(_window,53+expanded,expanded);
                [_optionsButton performClick:nil];
                assert(_optionsExpanded!=expanded);
            }
        }
        [self layout];
        assert(!_working && !_inSession && !_screen.forwarding && !testDestination);
        BOOL viewWasOn=_viewOnly.state,fullWasOn=_fullscreen.state;
        [_viewLabel performClick:nil];
        assert(_viewOnly.state!=viewWasOn && !_screen.forwarding);
        [_viewLabel performClick:nil];
        [_fullLabel performClick:nil];assert(_fullscreen.state!=fullWasOn);
        [_fullLabel performClick:nil];
        assert(_viewOnly.state==viewWasOn && _fullscreen.state==fullWasOn && !_screen.forwarding);
        assert(!_agent && !_working && !testDestination);
        puts("Adaptive home: sidebar, full-row actions, switches and five window sizes OK");

        // Exercise the production request, denial, stop, and timeout handling
        // without granting any actual process access or creating a socket.
        CGSize oldSize=_screen.videoSize;
        _screen.videoSize=CGSizeMake(1920,1080);
        _inSession=_transportReady=YES;
        NSString *stats=_stats.stringValue;
        _stats.stringValue=@"120 FPS    ·    1920 × 1080";
        [self layout];
        PZFixtureWallpaper *scene=[[PZFixtureWallpaper alloc] initWithFrame:_screen.frame];
        [_container addSubview:scene positioned:NSWindowAbove relativeTo:_screen];
        snapshotWorkspace(_window,55,NO);
        __weak App *owner=self;
        for (int scenario=0;scenario<3;scenario++) {
            PZFixtureAgent *peer=[PZFixtureAgent new];
            peer.state=PZAgentWaiting;peer.secondsLeft=78;
            peer.changed=^{ [owner agentStatusChanged]; };
            _agent=(id)peer;
            [self agentStatusChanged];
            assert(!_agentBadge.hidden && [_agentBadge.title containsString:@"01:18"]);
            assert(!NSIsEmptyRect(_screen.cursorExclusion));
            if (!scenario) { snapshotWorkspace(_window,56,NO);snapshotWorkspace(_window,57,YES); }
            peer.code=@"7E4A92";peer.state=PZAgentPending;
            [self agentStatusChanged];
            __block NSInteger decision=-1;
            [self askAgent:peer.code control:scenario!=0 decide:^(BOOL accepted){ decision=accepted; }];
            assert(decision==-1 && _window.attachedSheet && _agentSheet==_window.attachedSheet);
            PZGrantPanel *request=_agentSheet;
            assert(![self validateMenuItem:_settingsAgentItem]);
            if (scenario==0) {
                [request cancelOperation:nil];
                assert(!decision && !_agentSheet && !_window.attachedSheet);
                [peer stop];
            } else if (scenario==1) {
                for (NSView *child in request.contentView.subviews)
                    if ([child.identifier isEqual:@"mcp.approve"]) [(NSButton *)child performClick:nil];
                assert(decision==1 && !_window.attachedSheet && !_agentSheet);
                peer.state=PZAgentControl;peer.secondsLeft=263;
                [self agentStatusChanged];
                assert([_agentBadge.title containsString:@"04:23"] && _screen.agentHasPointer);
                snapshotWorkspace(_window,58,NO);snapshotWorkspace(_window,59,YES);
                peer.paused=YES;[self agentStatusChanged];assert([_agentBadge.title containsString:@"Пауза"]);
                snapshotWorkspace(_window,60,NO);
                [_agentBadge performClick:nil];
                assert(!_agent && !_screen.agentHasPointer && _agentBadge.hidden);
            } else {
                [peer stop];
                assert(!_agent && !_agentSheet && !_window.attachedSheet && decision==-1);
            }
        }
        [scene removeFromSuperview];
        _inSession=_transportReady=NO;
        _screen.videoSize=oldSize;_stats.stringValue=stats;
        [self layout];
        assert(!_screen.forwarding && !testDestination);
        puts("Consent UI: simulated view denial, explicit control, pause, stop and stale sheet OK");
    }
