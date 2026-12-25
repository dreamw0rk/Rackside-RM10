// SPDX-License-Identifier: GPL-3.0-or-later
    {
        assert(!_stripVisible && !_stripMenu.state && !_lensOn);
        assert([self validateMenuItem:_stripMenu] && [self.commandsForWindow containsObject:_stripMenu]);
        NSRect bounds=_window.contentView.bounds;
        NSPoint edge=NSMakePoint(NSMidX(bounds),NSMaxY(bounds)-5);
        NSPoint center=NSMakePoint(NSMidX(bounds),NSMidY(bounds));
        assert(PZAtRevealEdge(edge,bounds) && !PZAtRevealEdge(center,bounds));
        [self trackStripPoint:edge time:100 fullscreen:NO];
        assert(!_hoverDue);
        [self trackStripPoint:edge time:200 fullscreen:YES];
        [self stripTick:250000];
        assert(!_stripVisible && _hoverDue);
        [self stripTick:300000];
        assert(_stripVisible && !_stripPinned && !_strip.hidden && !NSIsEmptyRect(_screen.cursorExclusion));
        [self trackStripPoint:center time:400000 fullscreen:YES];
        [self stripTick:2200000];
        assert(!_stripVisible && NSIsEmptyRect(_screen.cursorExclusion));
        [self toggleStrip:nil];
        assert(_stripPinned && !_strip.hidden && [_strip.keys.firstObject.title isEqual:@"Alt + Tab"]);
        [self trackStripPoint:center time:3000000 fullscreen:YES];
        [self stripTick:7000000];
        assert(_stripVisible);
        [self favoriteKey:[_favoriteMenu itemWithTag:RNRemoteEnd]];
        [self favoriteKey:[_favoriteMenu itemWithTag:RNTaskManager]];
        assert(self.favoriteKeys.count==3 && [self.favoriteKeys.lastObject intValue]==RNTaskManager);
        assert(![self validateMenuItem:[_favoriteMenu itemWithTag:RNRemoteDelete]]);
        RNProfiles *reloaded=[[RNProfiles alloc] initWithDefaults:[NSUserDefaults rnTestDefaults]];
        assert([reloaded.settings[@"SessionFavorites"] isEqual:self.favoriteKeys]);
        testBoard=[RNTestBoard new];
        int before=languageRequests;
        [_strip.keys.lastObject performClick:nil];
        assert(languageRequests==before+1 && lastLayout.vk==0x1b &&
            lastLayout.modifiers==(MODIFIER_CTRL|MODIFIER_SHIFT));
        [self stripAction:PZInput sender:nil];
        assert(!_screen.forwarding && !_strip.keys.lastObject.enabled);
        [self stripAction:PZSendFavorite sender:_strip.keys.lastObject];
        assert(languageRequests==before+1);
        [self stripAction:PZInput sender:nil];
        assert(_screen.forwarding);
        [self favoriteKey:[_favoriteMenu itemWithTag:RNTaskManager]];
        [self favoriteKey:[_favoriteMenu itemWithTag:101]];
        if ([self.favoriteKeys.lastObject intValue]==101) {
            [_strip.keys.lastObject performClick:nil];
            assert(languageRequests==before+2 && lastLayout.vk==RNRowChord(_screen.shortcutRows.firstObject).vk);
        }
        testBoard=nil;
        [self favoriteKey:[_favoriteMenu itemWithTag:0]];
        assert([self.favoriteKeys isEqual:PZFavoriteDefaults()]);
        for (NSInteger p=1;p<=5;p++) {
            [_strip.quality selectItemWithTag:p];
            [_strip.quality sendAction:_strip.quality.action to:_strip.quality.target];
            assert(_preset.selectedTag==p && _fps.selectedTag==(p==3 ? 30:60));
            assert(_bitrate.selectedTag==[self presetRate:p]);
            assert(_sharpness==((p==1 || p==5) ? 50 : (p==2 || p==4) ? 25 : 0));
            assert(_betterChroma.state==(p!=3));
        }
        [self menuQuality:[_presetMenu itemWithTag:2]];
        assert(_preset.selectedTag==2 && _strip.quality.selectedTag==2);
        _requestMbps=60;
        [self selectQuality:1];
        [self syncStrip];
        assert(_bitrate.selectedTag==150 && _strip.quality.selectedTag==1 && !_strip.rejoin.hidden);
        assert([_strip.note containsString:@"150"]);
        [self selectQuality:5];
        assert(_bitrate.selectedTag==100);
        [self selectQuality:4];
        assert(_bitrate.selectedTag==25);
        [self selectQuality:1];
        _requestMbps=150;
        [self syncStrip];
        assert(_strip.rejoin.hidden && [_strip.note containsString:@"150"]);
        puts("Strip, safety guards, favorites and five OS quality presets OK");
    }
