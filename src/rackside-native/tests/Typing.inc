// SPDX-License-Identifier: GPL-3.0-or-later
// This translation unit is linked to stubLiSendKeyboardEvent, never to a host.
static RNTypingPlan *plan(NSString *text,BOOL ru,RNLayoutSwitch method) {
    return [[RNTypingPlan alloc] initWithText:text russian:ru method:method multiline:NO];
}
static void waitForTyping(Screen *s, NSTimeInterval limit) {
    NSDate *until=[NSDate dateWithTimeIntervalSinceNow:limit];
    while (s.typing && until.timeIntervalSinceNow>0)
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.005]];
}
static void testTyping(void) {
    NSMutableString *ascii=[NSMutableString string];
    for (int i=32;i<=126;i++) [ascii appendFormat:@"%c",i];
    RNTypingPlan *p=plan(ascii,NO,RNNoSwitch);
    assert(!p.problem && p.count==95 && !p.switches);
    NSMutableSet *seen=[NSMutableSet set];
    for (NSUInteger i=0;i<p.count;i++) {
        RNChord c=[p step:i].chord;
        assert(c.vk && (c.modifiers==0 || c.modifiers==MODIFIER_SHIFT));
        [seen addObject:@(c.vk*256+c.modifiers)];
    }
    assert(seen.count==95);
    NSString *letters=@"ёйцукенгшщзхъфывапролджэячсмитьбю";
    p=plan([letters stringByAppendingString:letters.uppercaseString],YES,RNNoSwitch);
    assert(p.count==66 && !p.problem);
    for (int i=0;i<33;i++) {
        assert([p step:i].chord.vk==[p step:i+33].chord.vk);
        assert(![p step:i].chord.modifiers && [p step:i+33].chord.modifiers==MODIFIER_SHIFT);
    }
    p=plan(@"ЯёЙ№.,!?",YES,RNNoSwitch);
    int ruKeys[]={'Z',0xc0,'Q','3',0xbf,0xbf,'1','7'};
    assert(p.count==8);
    for (int i=0;i<8;i++) assert([p step:i].chord.vk==ruKeys[i]);
    assert(![p step:4].chord.modifiers && [p step:5].chord.modifiers==MODIFIER_SHIFT);
    p=plan(@"a\r\nb\tc\rd\ne",NO,RNNoSwitch);
    assert(p.count==9 && [p step:1].chord.vk==32 && [p step:3].chord.vk==32);
    p=[[RNTypingPlan alloc] initWithText:@"1\r\n2\t3" russian:NO method:RNNoSwitch multiline:YES];
    assert(p.count==5 && [p step:1].chord.vk==13 && [p step:3].chord.vk==32);
    for (NSString *text in @[@"",@"hello🦊",@"aß",@"abcЯ",@"a\033",
          [@"x" stringByPaddingToLength:RNTextLimit+1 withString:@"x" startingAtIndex:0]]) {
        p=plan(text,NO,RNNoSwitch);
        assert(p.problem && !p.count);
    }
    for (int method=RNWinSpace;method<=RNCtrlSpace;method++) {
        p=plan(@"AbЯ",NO,method);
        assert(p.count==5 && p.switches==2 && [p step:2].change && [p step:4].change);
        assert([p step:3].chord.vk=='Z');
        assert([p step:2].chord.modifiers==(method==RNWinSpace ? MODIFIER_META :
                method==RNAltShift ? MODIFIER_ALT : MODIFIER_CTRL));
    }
    for (RNKeySet set=RNAstraKeys;set<=RNCitrixKeys;set++)
        assert(!RNMapProblem(RNDefaultMap(set)));
    NSMutableArray *custom=[RNDefaultMap(RNAstraKeys) mutableCopy];
    custom[1]=custom[0];
    assert(RNMapProblem(custom));
    custom[1]=@[@('J'),@0x76,@(MODIFIER_CTRL|MODIFIER_ALT)];
    assert(RNMapProblem(custom));
    custom[1]=@[@('J'),@('Z'),@(MODIFIER_CTRL|MODIFIER_SHIFT)];
    assert(!RNMapProblem(custom));
    TestScreen *s=[[TestScreen alloc] initWithFrame:NSMakeRect(0,0,960,600)];
    kcount=0;
    assert(![s startTyping:p rate:25] && !s.typing);
    s.forwarding=YES;
    __block int requests=0;
    s.requestTyping=^{ requests++; };
    assert([s performKeyEquivalent:key(9,NSEventModifierFlagShift|NSEventModifierFlagCommand)]);
    assert(requests==1 && kcount==0);
    s.forwarding=NO;
    assert(![s performKeyEquivalent:key(9,NSEventModifierFlagShift|NSEventModifierFlagCommand)]);
    assert(requests==1 && kcount==0);
    s.forwarding=YES;
    __block int fast=0, layout=0, read=0, uncertain=0;
    s.requestQuickPaste=^{ fast++; };
    s.requestLanguage=^{ layout++; };
    s.requestCopyText=^{ read++; };
    s.layoutUncertain=^{ uncertain++; };
    s.macShortcuts=YES;
    assert([s performKeyEquivalent:key(9,NSEventModifierFlagCommand)]);
    assert([s performKeyEquivalent:key(37,NSEventModifierFlagCommand)]);
    assert([s performKeyEquivalent:key(8,NSEventModifierFlagCommand|NSEventModifierFlagShift)]);
    assert(fast==1 && layout==1 && read==1 && !kcount);
    assert([s sendChord:RNLayoutChord(RNAltShift)] && [s sendChord:RNLayoutChord(RNCtrlShift)]);
    int langKeys[]={0xa4,0xa0,-0xa0,-0xa4,0xa2,0xa0,-0xa0,-0xa2};
    assert(kcount==8 && !memcmp(keys,langKeys,sizeof langKeys));
    s.macShortcuts=NO;
    s.followLanguage=YES;
    kcount=0;
    [s flagsChanged:key(57,NSEventModifierFlagCapsLock)];
    assert(!kcount);
    s.followLanguage=NO;
    __weak TestScreen *target=s;
    s.requestQuickPaste=^{ assert([target startTyping:plan(@"A",NO,RNWinSpace) rate:25]); };
    kcount=0;
    [s flagsChanged:key(55,NSEventModifierFlagCommand)];
    assert([s performKeyEquivalent:key(9,NSEventModifierFlagCommand)]);
    [s keyUp:key(9,NSEventModifierFlagCommand)];
    [s flagsChanged:key(55,0)];
    assert(s.typing);
    waitForTyping(s,.60);
    assert(!s.typing && kcount==4 && keys[1]=='A');
    puts("Quick paste survives Command release and sends one requested character OK");
    s.requestQuickPaste=nil;
    kcount=0;
    assert([s startTyping:plan(@"Я",NO,RNWinSpace) rate:25]);
    waitForTyping(s,.30);
    [s cancelTyping];
    assert(uncertain==1 && kcount==4);
    kcount=0;
    failVK=0x20;
    assert([s startTyping:plan(@"Я",NO,RNWinSpace) rate:25]);
    waitForTyping(s,.35);
    assert(!s.typing && uncertain==2 && kcount==2 && keys[0]==0x5b && keys[1]==-0x5b);
    failVK=0;
    s.layoutShortcut=RNCtrlSpace;
    [s keyDown:key(49,NSEventModifierFlagControl)];
    [s keyUp:key(49,NSEventModifierFlagControl)];
    assert(uncertain==3);
    s.layoutShortcut=RNCtrlShift;
    [s flagsChanged:key(59,NSEventModifierFlagControl)];
    [s flagsChanged:key(56,NSEventModifierFlagControl|NSEventModifierFlagShift)];
    [s flagsChanged:key(56,NSEventModifierFlagControl)];
    [s flagsChanged:key(59,0)];
    assert(uncertain==4 && s.inputIdle);
    [s flagsChanged:key(59,NSEventModifierFlagControl)];
    [s flagsChanged:key(56,NSEventModifierFlagControl|NSEventModifierFlagShift)];
    [s keyDown:key(53,NSEventModifierFlagControl|NSEventModifierFlagShift)];
    [s keyUp:key(53,NSEventModifierFlagControl|NSEventModifierFlagShift)];
    [s flagsChanged:key(56,NSEventModifierFlagControl)];
    [s flagsChanged:key(59,0)];
    assert(uncertain==4 && s.inputIdle);
    assert([s remoteCommand:RNChangeLanguage] && uncertain==5);
    puts("Physical language shortcuts, failed toggle and unrelated Ctrl+Shift+Esc OK");
    kcount=0;
    s.shortcutRows=custom;
    NSEventModifierFlags flags=NSEventModifierFlagCommand|NSEventModifierFlagOption;
    assert([s performKeyEquivalent:key(38,flags)]);
    int customKeys[]={0xa2,0xa0,'Z',-'Z',-0xa0,-0xa2};
    assert(kcount==6 && !memcmp(keys,customKeys,sizeof customKeys));
    s.shortcutRows=RNDefaultMap(RNCitrixKeys);
    kcount=0;
    assert([s performKeyEquivalent:key(3,flags)]);
    assert(kcount==4 && keys[0]==0xa2 && keys[1]==0x71 && keys[2]==-0x71 && keys[3]==-0xa2);
    kcount=0;
    p=plan(@"Aя",NO,RNWinSpace);
    assert([s startTyping:p rate:50]);
    assert(![s startTyping:p rate:50]);
    double start=NSDate.timeIntervalSinceReferenceDate;
    waitForTyping(s,2);
    int expected[]={0xa0,'A',-'A',-0xa0,0x5b,32,-32,-0x5b,'Z',-'Z',0x5b,32,-32,-0x5b};
    assert(!s.typing && kcount==14 && !memcmp(keys,expected,sizeof expected));
    assert(NSDate.timeIntervalSinceReferenceDate-start>=.58);
    assert(!p.count);
    kcount=0;
    assert([s startTyping:plan(@"abcdefghijkl",NO,RNNoSwitch) rate:10]);
    waitForTyping(s,.25);
    assert(kcount==2 && s.typing);
    [s keyDown:key(53,0)];
    assert(!s.typing);
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.2]];
    assert(kcount==2);
    assert([s startTyping:plan(@"abc",NO,RNNoSwitch) rate:25]);
    [s resignFirstResponder];
    assert(!s.typing);
    assert([s startTyping:plan(@"abc",NO,RNNoSwitch) rate:25]);
    s.forwarding=NO;
    s.forwarding=YES;
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.24]];
    assert(!s.typing && kcount==2);
    assert([s startTyping:plan(@"abc",NO,RNNoSwitch) rate:25]);
    atomic_store(&stopping,true);
    waitForTyping(s,.45);
    assert(!s.typing && kcount==2);
    atomic_store(&stopping,false);
    kcount=0; failVK='A';
    assert([s startTyping:plan(@"Aa",NO,RNNoSwitch) rate:25]);
    waitForTyping(s,.45);
    assert(!s.typing && kcount==2 && keys[0]==0xa0 && keys[1]==-0xa0);
    failVK=0;
    puts("EN/RU, mixed layouts, safe whitespace, modifiers, cancellation, focus, disconnect and shortcut maps OK");
}
