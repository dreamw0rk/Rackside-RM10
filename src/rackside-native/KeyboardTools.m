// SPDX-License-Identifier: GPL-3.0-or-later
#import "KeyboardTools.h"

// Physical US and Russian PC (ЙЦУКЕН) keys, independent of the Mac layout.
// There is no Unicode input channel beyond USB HID.
static RNChord characterKey(unichar c,BOOL ru) {
    static const unichar base[][64]={u"`1234567890-=qwertyuiop[]\\asdfghjkl;'zxcvbnm,./ ",
                                      u"ё1234567890-=йцукенгшщзхъ\\фывапролджэячсмитьбю. "};
    static const unichar shift[][64]={u"~!@#$%^&*()_+QWERTYUIOP{}|ASDFGHJKL:\"ZXCVBNM<>? ",
                                       u"Ё!\"№;%:?*()_+ЙЦУКЕНГШЩЗХЪ/ФЫВАПРОЛДЖЭЯЧСМИТЬБЮ, "};
    static const uint8_t key[]={
        0xc0,'1','2','3','4','5','6','7','8','9','0',0xbd,0xbb,
        'Q','W','E','R','T','Y','U','I','O','P',0xdb,0xdd,0xdc,
        'A','S','D','F','G','H','J','K','L',0xba,0xde,
        'Z','X','C','V','B','N','M',0xbc,0xbe,0xbf,0x20
    };
    for (unsigned i=0;i<sizeof(key);i++) {
        if (base[ru][i]==c) return (RNChord){key[i],0};
        if (shift[ru][i]==c) return (RNChord){key[i],MODIFIER_SHIFT};
    }
    return (RNChord){0};
}
@implementation RNTypingPlan {
    NSMutableData *_steps;
}
- (void)clear {
    if (_steps.length) memset_s(_steps.mutableBytes,_steps.length,0,_steps.length);
    _steps=nil;
    _count=_characters=_switches=0;
}
- (void)dealloc { [self clear]; }
- (void)append:(RNChord)chord change:(BOOL)change {
    RNTypingStep step={chord,change};
    [_steps appendBytes:&step length:sizeof(step)];
    _count++;
    if (change) _switches++;
    else _characters++;
}
- (RNTypingStep)step:(NSUInteger)index {
    return index<_count ? ((const RNTypingStep *)_steps.bytes)[index] : (RNTypingStep){0};
}
- (instancetype)initWithText:(NSString *)text russian:(BOOL)ru method:(RNLayoutSwitch)method multiline:(BOOL)multiline {
    if (!(self=[super init])) return nil;
    if (!text.length) { _problem=@"В буфере обмена нет текста."; return self; }
    if (text.length>RNTextLimit) { _problem=@"За один раз можно ввести до 4096 символов."; return self; }
    BOOL initial=ru;
    RNChord toggle={0};
    if (method==RNWinSpace) toggle=RNSystemChord(RNChangeLanguage);
    if (method==RNAltShift) toggle=(RNChord){0xa0,MODIFIER_ALT};
    if (method==RNCtrlShift) toggle=(RNChord){0xa0,MODIFIER_CTRL};
    // Allocate the entire plan up front so no reallocated buffer retains previous keys.
    _steps=[NSMutableData dataWithCapacity:(text.length*2+1)*sizeof(RNTypingStep)];
    for (NSUInteger i=0;i<text.length;i++) {
        unichar c=[text characterAtIndex:i];
        if (c=='\r' && i+1<text.length && [text characterAtIndex:i+1]=='\n') i++;
        if (c=='\r' || c=='\n' || c==0x2028 || c==0x2029) {
            [self append:(RNChord){multiline?13:32,0} change:NO];
            continue;
        }
        if (c=='\t' || c==0xa0 || c==0x202f) c=' ';
        RNChord key=characterKey(c,ru);
        if (!key.vk) {
            key=characterKey(c,!ru);
            if (!key.vk || !toggle.vk) {
                _problem=key.vk ? @"Нужна другая раскладка. Выберите её или разрешите смену языка." :
                    [NSString stringWithFormat:@"Символ в позиции %lu нельзя набрать в EN или RU. Ввод не начат.",(unsigned long)i+1];
                [self clear]; return self;
            }
            [self append:toggle change:YES];
            ru=!ru;
        }
        [self append:key change:NO];
    }
    if (initial!=ru) [self append:toggle change:YES];
    return self;
}
@end

NSArray<NSNumber *> *RNSourceKeys(void) {
    static NSArray *keys;
    static dispatch_once_t once;
    dispatch_once(&once,^{
        NSMutableArray *values=[NSMutableArray arrayWithObject:@0];
        for (const char *s="ABCEFGIJLNPRSTUXYZ4567890";*s;s++) [values addObject:@(*s)];
        keys=[values copy];
    });
    return keys;
}
static NSDictionary *otherKeys(void) {
    return @{@9:@"Tab",@13:@"Enter",@19:@"Pause",@27:@"Esc",@32:@"Пробел",
             @33:@"Page Up",@34:@"Page Down",@35:@"End",@36:@"Home",@37:@"←",@38:@"↑",
             @39:@"→",@40:@"↓",@45:@"Insert",@46:@"Delete",@8:@"Backspace"};
}
NSArray<NSNumber *> *RNTargetKeys(void) {
    static NSArray *keys;
    static dispatch_once_t once;
    dispatch_once(&once,^{
        NSMutableArray *values=[[[otherKeys() allKeys] sortedArrayUsingSelector:@selector(compare:)] mutableCopy];
        for (int i=0x70;i<=0x7b;i++) [values addObject:@(i)];
        for (int i='A';i<='Z';i++) [values addObject:@(i)];
        for (int i='0';i<='9';i++) [values addObject:@(i)];
        keys=[values copy];
    });
    return keys;
}
NSString *RNTargetTitle(unsigned key) {
    if (key>=0x70 && key<=0x7b) return [NSString stringWithFormat:@"F%u",key-0x6f];
    return otherKeys()[@(key)] ?: [NSString stringWithFormat:@"%c",key];
}
NSString *RNChordTitle(RNChord chord) {
    NSMutableArray *parts=[NSMutableArray array];
    if (chord.modifiers&MODIFIER_CTRL) [parts addObject:@"Ctrl"];
    if (chord.modifiers&MODIFIER_ALT) [parts addObject:@"Alt"];
    if (chord.modifiers&MODIFIER_SHIFT) [parts addObject:@"Shift"];
    if (chord.modifiers&MODIFIER_META) [parts addObject:@"Win"];
    [parts addObject:RNTargetTitle(chord.vk)];
    return [parts componentsJoinedByString:@" + "];
}
RNChord RNRowChord(NSArray *row) {
    return (RNChord){[row[1] unsignedCharValue],[row[2] unsignedCharValue]};
}
NSString *RNMapProblem(id rows) {
    NSString *bad=@"Проверьте клавиши и модификаторы.";
    if (![rows isKindOfClass:NSArray.class] || [rows count]!=RNShortcutCount) return bad;
    NSMutableSet *used=[NSMutableSet set];
    for (NSArray *row in rows) {
        if (![row isKindOfClass:NSArray.class] || row.count!=3) return bad;
        for (NSNumber *n in row)
            if (![n isKindOfClass:NSNumber.class] || ![n isEqual:@(n.unsignedCharValue)]) return bad;
        RNChord chord=RNRowChord(row);
        if (![RNSourceKeys() containsObject:row[0]] || ![RNTargetKeys() containsObject:row[1]] ||
            (chord.modifiers & ~(MODIFIER_META|MODIFIER_CTRL|MODIFIER_SHIFT|MODIFIER_ALT))) return bad;
        if (![row[0] intValue]) continue;
        if ([used containsObject:row[0]]) return @"Назначьте каждой команде своё сочетание на Mac.";
        [used addObject:row[0]];
        if (chord.vk>=0x70 && chord.vk<=0x7b &&
            (chord.modifiers&MODIFIER_CTRL) && (chord.modifiers&MODIFIER_ALT))
            return @"Ctrl + Alt + F1–F12 может переключить Astra в текстовую консоль. Выберите другие клавиши.";
    }
    return nil;
}
NSArray *RNDefaultMap(RNKeySet set) {
    if (set==RNNoKeys) return @[];
    if (set==RNCitrixKeys)
        return @[@[@('F'),@0x71,@(MODIFIER_CTRL)],@[@('T'),@9,@(MODIFIER_ALT)],
                 @[@('E'),@0x23,@(MODIFIER_CTRL|MODIFIER_ALT)],@[@('R'),@0x1b,@(MODIFIER_CTRL|MODIFIER_SHIFT)],
                 @[@('L'),@32,@(MODIFIER_META)],@[@('B'),@0x13,@(MODIFIER_CTRL|MODIFIER_ALT)]];
    return @[@[@('F'),@0x79,@(MODIFIER_ALT)],@[@('T'),@9,@(MODIFIER_ALT)],
             @[@('E'),@('E'),@(MODIFIER_META)],@[@('R'),@0x71,@(MODIFIER_ALT)],
             @[@('L'),@32,@(MODIFIER_META)],@[@('B'),@('D'),@(MODIFIER_META)]];
}
NSArray *RNRows(NSDictionary *settings,RNKeySet set) {
    if (set==RNNoKeys) return @[];
    NSArray *rows=settings[set==RNCitrixKeys ? @"CitrixKeys" : @"AstraKeys"];
    return RNMapProblem(rows) ? RNDefaultMap(set) : rows;
}
