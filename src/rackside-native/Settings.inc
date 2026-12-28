// SPDX-License-Identifier: GPL-3.0-or-later
// Existing menu items are the source of truth for profile values and validation.
// The settings window has no independent copy of the video or input profile.
- (void)syncPreferences {
    if (!_preferences) return;
    [_preferences updateProfile:[_profilePicker labelForSegment:_profiles.active]
                          state:_agent.state paused:_agent.paused];
}
- (PZPreferences *)preferencesController {
    if (_preferences) return _preferences;
    NSArray *(^items)(NSMenu *,SEL)=^NSArray *(NSMenu *menu,SEL action) {
        NSMutableArray *options=[NSMutableArray array];
        for (NSMenuItem *item in menu.itemArray) if (item.action==action) [options addObject:item];
        return options;
    };
    NSArray *general=@[
        [PZSetting setting:@"Профиль" symbol:@"house" items:items(_profileMenu,@selector(changeProfile:))],
        [PZSetting setting:@"Автовыбор профиля" symbol:@"arrow.triangle.branch" items:@[_autoMenu]],
        [PZSetting setting:@"Значок в строке меню" symbol:@"menubar.rectangle" items:@[_iconMenu]],
        [PZSetting setting:@"Восстанавливать соединение" symbol:@"arrow.clockwise" items:@[_recoveryMenu]],
        [PZSetting setting:@"Автокачество при нагрузке" symbol:@"speedometer" items:@[_qualityMenu]]
    ];
    NSArray *image=@[
        [PZSetting setting:@"Масштаб на Mac" symbol:@"display" items:items(_imageMenu,@selector(scaleImage:))],
        [PZSetting setting:@"Резкость текста" symbol:@"textformat" items:items(_imageMenu,@selector(sharpenImage:))],
        [PZSetting setting:@"Цвет источника" symbol:@"paintpalette" items:items(_imageMenu,@selector(sourceColor:))],
        [PZSetting setting:@"Уточнение текста 4:2:2" symbol:@"character.magnify" items:@[_detail422]],
        [PZSetting setting:@"Цвет мелкого текста" symbol:@"textformat.size.smaller" items:@[_textColor]],
        [PZSetting setting:@"Восстановление цветовых границ" symbol:@"circle.lefthalf.filled" items:@[_betterChroma]],
        [PZSetting setting:@"Быстрая прокрутка и перетаскивание" symbol:@"arrow.up.and.down" items:@[_fastMotionItem]]
    ];
    NSArray *input=@[
        [PZSetting setting:@"Локальный курсор" symbol:@"cursorarrow" items:@[_cursorMenu]],
        [PZSetting setting:@"Быстрая мышь" symbol:@"computermouse" items:@[_fastPointerItem]],
        [PZSetting setting:@"Сочетания ⌘ как Ctrl" symbol:@"command" items:@[_macMenu]],
        [PZSetting setting:@"Быстрая вставка строки по ⌘V" symbol:@"doc.on.clipboard" items:@[_quickPaste]],
        [PZSetting setting:@"Следовать за языком Mac" symbol:@"globe" items:@[_followMac]],
        [PZSetting setting:@"Скорость прокрутки" symbol:@"arrow.up.and.down" items:items(_scrollMenu,@selector(scrollSpeed:))]
    ];
    NSString *helper=[NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Contents/Helpers/prizma-mcp"];
    _preferences=[[PZPreferences alloc] initWithDefaults:NSUserDefaults.standardUserDefaults
        pages:@[general,image,input] helper:helper pasteboard:nil];
    __weak App *weak=self;
    _preferences.validateAction=^BOOL(NSMenuItem *item) {
        App *app=weak;
        return app && !app->_quitting && !app->_window.attachedSheet && !app->_agent &&
            item.target==app && [app validateMenuItem:item];
    };
    _preferences.performAction=^(NSMenuItem *item) {
        App *app=weak;
        if (!app || ![app validateMenuItem:item]) return;
        [NSApp sendAction:item.action to:app from:item];
        [app syncPreferences];
    };
    [self syncPreferences];
    return _preferences;
}
- (void)showPreferences:(id)sender {
    if (_window.attachedSheet || NSApp.modalWindow || _transitioning || _quitting || _capture || _management) return;
    if (_screen.typing || _agent.state==PZAgentPending) return;
    if (![_window makeFirstResponder:nil]) return;
    [_agent pause];
    [_screen releaseAll];
    PZPreferences *prefs=[self preferencesController];
    if (sender==_settingsAgentItem) [prefs selectPane:PZAgentPane];
    [self syncPreferences];
    [prefs showWindow:self];
    [prefs.window makeKeyAndOrderFront:self];
}
