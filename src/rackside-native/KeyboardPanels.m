// SPDX-License-Identifier: GPL-3.0-or-later
#import "KeyboardPanels.h"

static NSTextField *caption(NSView *parent,NSString *text,NSRect frame) {
    NSTextField *field=[NSTextField wrappingLabelWithString:text];
    field.frame=frame;
    field.textColor=NSColor.secondaryLabelColor;
    field.font=[NSFont systemFontOfSize:13];
    [parent addSubview:field];
    return field;
}
static NSPopUpButton *popup(NSView *parent,id owner,SEL action,NSString *label,NSRect frame) {
    NSPopUpButton *button=[[NSPopUpButton alloc] initWithFrame:frame pullsDown:NO];
    button.accessibilityLabel=label;
    button.target=owner;
    button.action=action;
    [parent addSubview:button];
    return button;
}
static void option(NSPopUpButton *button,NSString *text,NSInteger tag) {
    [button addItemWithTitle:text];
    button.lastItem.tag=tag;
}
static NSButton *check(NSView *parent,id owner,SEL action,NSString *title,NSRect frame) {
    NSButton *button=[NSButton checkboxWithTitle:title target:owner action:action];
    button.frame=frame;
    [parent addSubview:button];
    return button;
}

@implementation RNTypingDialog {
    NSString *_text;
    NSPopUpButton *_layout,*_method,*_rate;
    NSButton *_enter,*_send,*_quick;
    NSTextField *_summary;
}
- (instancetype)initWithText:(NSString *)text host:(NSString *)host settings:(NSDictionary *)settings {
    if (!(self=[super init])) return nil;
    _text=[text copy];
    _alert=[NSAlert new];
    _alert.messageText=@"Ввести текст с Mac?";
    _alert.informativeText=[NSString stringWithFormat:
        @"RM10 · %@\nПроверьте поле ввода на удалённом компьютере и выключите Caps Lock. Esc остановит набор.",host];
    NSView *form=[[NSView alloc] initWithFrame:NSMakeRect(0,0,452,282)];
    _alert.accessoryView=form;
    _send=[_alert addButtonWithTitle:@"Ввести"];
    _send.keyEquivalent=@"";
    [_alert addButtonWithTitle:@"Отмена"].keyEquivalent=@"\033";
    NSArray *titles=@[@"Текущая раскладка ПК",@"Смена языка на ПК",@"Скорость ввода"];
    for (int i=0;i<3;i++) caption(form,titles[i],NSMakeRect(0,250-i*38,200,21));
    _layout=popup(form,self,@selector(update:),titles[0],NSMakeRect(203,246,248,30));
    option(_layout,@"Английская · US",0);
    option(_layout,@"Русская · ЙЦУКЕН",1);
    if ([settings[@"ConfirmLayout"] boolValue]) {
        option(_layout,@"Выберите язык ПК…",-1);
        [_layout selectItemWithTag:-1];
    } else [_layout selectItemWithTag:[settings[@"TypingRussian"] boolValue]];
    _method=popup(form,self,@selector(update:),titles[1],NSMakeRect(203,208,248,30));
    option(_method,@"Не переключать",RNNoSwitch);
    option(_method,@"Win + Пробел",RNWinSpace);
    option(_method,@"Alt + Shift",RNAltShift);
    option(_method,@"Ctrl + Shift",RNCtrlShift);
    option(_method,@"Ctrl + Пробел",RNCtrlSpace);
    [_method selectItemWithTag:[settings[@"TypingMethod"] integerValue]];
    _rate=popup(form,self,@selector(update:),titles[2],NSMakeRect(203,170,248,30));
    option(_rate,@"10 символов/с",10);
    option(_rate,@"25 символов/с",25);
    option(_rate,@"50 символов/с",50);
    if (![_rate selectItemWithTag:[settings[@"TypingRate"] integerValue]]) [_rate selectItemWithTag:25];
    _quick=check(form,self,@selector(update:),@"Вставлять одну строку по ⌘V без подтверждения",NSMakeRect(0,134,450,26));
    _quick.toolTip=@"Настройка для текущего профиля. Многострочный текст всегда требует подтверждения.";
    _quick.state=[settings[@"QuickPaste"] boolValue];
    _enter=check(form,self,@selector(update:),@"Передать переносы строк клавишей Enter",NSMakeRect(0,102,450,26));
    _enter.enabled=[text rangeOfCharacterFromSet:NSCharacterSet.newlineCharacterSet].location!=NSNotFound;
    _summary=caption(form,@"",NSMakeRect(0,0,448,94));
    [self update:nil];
    return self;
}
- (void)update:(id)sender {
    [_plan clear];
    if (_layout.selectedTag<0) {
        _plan=nil;
        _send.enabled=NO;
        _summary.textColor=NSColor.secondaryLabelColor;
        _summary.stringValue=@"Проверьте раскладку в окне на удалённом компьютере и выберите её в первой строке.";
        return;
    }
    _plan=[[RNTypingPlan alloc] initWithText:_text russian:_layout.selectedTag==1
        method:_method.selectedTag multiline:_enter.state];
    _send.enabled=_plan.count>0 && !_plan.problem;
    _summary.textColor=(_plan.problem || _enter.state) ? NSColor.systemRedColor : NSColor.secondaryLabelColor;
    if (_plan.problem) { _summary.stringValue=_plan.problem; return; }
    NSString *lines=_enter.state ? @"Enter может отправить сообщение или выполнить команду. Tab заменится пробелом." :
        @"Переносы строк и табуляция заменятся пробелами.";
    NSString *change=_plan.switches ? @"\nНужны ровно две раскладки EN и RU. После набора вернётся исходная." : @"";
    _summary.stringValue=[NSString stringWithFormat:@"Символов · %lu     Смен языка · %lu\n%@%@",
        (unsigned long)_plan.characters,(unsigned long)_plan.switches,lines,change];
}
- (NSDictionary *)preferences {
    return @{@"TypingRussian":@(_layout.selectedTag==1),@"LayoutUncertain":@NO,@"TypingMethod":@(_method.selectedTag),
             @"TypingRate":@(_rate.selectedTag),@"QuickPaste":@(_quick.state==NSControlStateValueOn)};
}
@end

static const int bits[]={MODIFIER_CTRL,MODIFIER_ALT,MODIFIER_SHIFT,MODIFIER_META};
@implementation RNShortcutEditor {
    NSSegmentedControl *_sets;
    NSPopUpButton *_source[RNShortcutCount],*_target[RNShortcutCount];
    NSButton *_mod[RNShortcutCount][4],*_save;
    NSTextField *_notice;
    NSArray *_maps[2];
    RNKeySet _selected;
}
- (instancetype)initWithSettings:(NSDictionary *)settings profile:(NSString *)name {
    if (!(self=[super init])) return nil;
    _maps[0]=RNRows(settings,RNAstraKeys);
    _maps[1]=RNRows(settings,RNCitrixKeys);
    _selected=[settings[@"KeySet"] integerValue]==RNCitrixKeys ? RNCitrixKeys : RNAstraKeys;
    _alert=[NSAlert new];
    _alert.messageText=@"Сочетания клавиш";
    _alert.informativeText=[NSString stringWithFormat:
        @"Профиль «%@». Выбранный набор действует только при вводе в окне сеанса. Слева выберите клавиши Mac, справа — команду на ПК.",name];
    _save=[_alert addButtonWithTitle:@"Сохранить"];
    [_alert addButtonWithTitle:@"Отмена"].keyEquivalent=@"\033";
    NSView *form=[[NSView alloc] initWithFrame:NSMakeRect(0,0,530,365)];
    _alert.accessoryView=form;
    _sets=[NSSegmentedControl segmentedControlWithLabels:@[@"Astra",@"Citrix"]
        trackingMode:NSSegmentSwitchTrackingSelectOne target:self action:@selector(selectSet:)];
    _sets.segmentDistribution=NSSegmentDistributionFillEqually;
    _sets.frame=NSMakeRect(0,330,279,32);
    _sets.selectedSegment=_selected;
    _sets.accessibilityLabel=@"Набор сочетаний";
    [form addSubview:_sets];
    NSButton *reset=[NSButton buttonWithTitle:@"Сбросить набор" target:self action:@selector(resetSet:)];
    reset.frame=NSMakeRect(354,330,176,32);
    [form addSubview:reset];
    caption(form,@"На Mac",NSMakeRect(5,296,92,20));
    caption(form,@"Модификаторы на ПК",NSMakeRect(134,296,228,20));
    caption(form,@"Клавиша",NSMakeRect(409,296,110,20));
    NSArray *labels=@[@"Ctrl",@"Alt",@"Shift",@"Win"];
    for (int i=0;i<RNShortcutCount;i++) {
        CGFloat y=258-37*i;
        NSString *label=[NSString stringWithFormat:@"Сочетание %d",i+1];
        _source[i]=popup(form,self,@selector(changed:),[label stringByAppendingString:@" на Mac"],NSMakeRect(0,y,102,30));
        for (NSNumber *number in RNSourceKeys())
            option(_source[i],number.intValue ? [NSString stringWithFormat:@"⌥⌘%c",number.intValue] : @"Выкл.",number.intValue);
        caption(form,@"→",NSMakeRect(109,y+5,24,22));
        for (int j=0;j<4;j++) {
            NSButton *button=check(form,self,@selector(changed:),labels[j],NSMakeRect(134+66*j,y+2,66,26));
            button.accessibilityLabel=[NSString stringWithFormat:@"%@ · %@",label,labels[j]];
            _mod[i][j]=button;
        }
        _target[i]=popup(form,self,@selector(changed:),[label stringByAppendingString:@" на ПК"],NSMakeRect(402,y,128,30));
        for (NSNumber *number in RNTargetKeys()) option(_target[i],RNTargetTitle(number.intValue),number.intValue);
    }
    _notice=caption(form,@"",NSMakeRect(5,0,520,59));
    [self loadSet];
    return self;
}
- (void)loadSet {
    for (int i=0;i<RNShortcutCount;i++) {
        NSArray *row=_maps[_selected][i];
        [_source[i] selectItemWithTag:[row[0] integerValue]];
        [_target[i] selectItemWithTag:[row[1] integerValue]];
        for (int j=0;j<4;j++) _mod[i][j].state=([row[2] intValue]&bits[j])!=0;
    }
    [self changed:nil];
}
- (void)selectSet:(id)sender {
    _selected=_sets.selectedSegment;
    [self loadSet];
}
- (void)resetSet:(id)sender {
    _maps[_selected]=RNDefaultMap(_selected);
    [self loadSet];
}
- (void)changed:(id)sender {
    NSMutableArray *rows=[NSMutableArray array];
    for (int i=0;i<RNShortcutCount;i++) {
        int mask=0;
        BOOL enabled=_source[i].selectedTag!=0;
        _target[i].enabled=enabled;
        for (int j=0;j<4;j++) {
            if (_mod[i][j].state) mask|=bits[j];
            _mod[i][j].enabled=enabled;
        }
        [rows addObject:@[@(_source[i].selectedTag),@(_target[i].selectedTag),@(mask)]];
    }
    _maps[_selected]=[rows copy];
    NSString *error=RNMapProblem(_maps[_selected]);
    if (!error && RNMapProblem(_maps[1-_selected]))
        error=_selected==RNAstraKeys ? @"Исправьте сочетания в наборе Citrix." : @"Исправьте сочетания в наборе Astra.";
    _save.enabled=!error;
    _notice.textColor=error ? NSColor.systemRedColor : NSColor.secondaryLabelColor;
    _notice.stringValue=error ?: (_selected==RNCitrixKeys ?
        @"Для полноэкранного режима через Ctrl + F2 нужно включить эту команду в Citrix Workspace для Linux." :
        @"Команды зависят от настроек рабочего стола Astra. Учитывается физическое положение клавиши на клавиатуре Mac.");
}
- (NSDictionary *)preferences {
    return @{@"AstraKeys":_maps[0],@"CitrixKeys":_maps[1],@"KeySet":@(_selected)};
}
@end
