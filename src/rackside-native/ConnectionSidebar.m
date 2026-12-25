// SPDX-License-Identifier: GPL-3.0-or-later
#import "ConnectionSidebar.h"

static NSTextField *caption(NSString *text,CGFloat size,CGFloat weight,NSColor *color) {
    NSTextField *label=[NSTextField labelWithString:text];
    label.font=[NSFont systemFontOfSize:size weight:weight];
    label.textColor=color;
    label.maximumNumberOfLines=1;
    label.lineBreakMode=NSLineBreakByTruncatingTail;
    return label;
}
static NSButton *glyph(NSString *symbol,NSString *title,CGFloat size,id target,SEL selector) {
    NSImage *image=[NSImage imageWithSystemSymbolName:symbol accessibilityDescription:title];
    NSButton *b=[NSButton buttonWithImage:image target:target action:selector];
    b.bordered=NO;
    b.symbolConfiguration=[NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightMedium];
    b.toolTip=b.accessibilityLabel=title;
    b.contentTintColor=NSColor.controlAccentColor;
    return b;
}
@interface RNConnectionDocument : NSView
@end
@implementation RNConnectionDocument
- (BOOL)isFlipped { return YES; }
@end

// An explicit play button spanning both labels, plus a separate info button.
// Focus, filtering and scrolling never start a session.
@interface RNConnectionRow : NSView
@property(nonatomic,readonly) PRConnection *entry;
@property(nonatomic,readonly) NSButton *open,*info;
@property(nonatomic) BOOL current;
@end
@implementation RNConnectionRow {
    NSImageView *_play;
    NSTextField *_name,*_ip;
    NSTrackingArea *_tracking;
    BOOL _hover;
}
- (instancetype)initWithItem:(PRConnection *)item target:(id)target {
    if (!(self=[super initWithFrame:NSZeroRect])) return nil;
    _entry=item;
    _name=caption(item.title,14,NSFontWeightSemibold,NSColor.labelColor);
    _ip=caption(item.host,12,NSFontWeightRegular,NSColor.secondaryLabelColor);
    _ip.font=[NSFont monospacedDigitSystemFontOfSize:12 weight:NSFontWeightRegular];
    _play=[NSImageView imageViewWithImage:[NSImage imageWithSystemSymbolName:@"play.circle.fill" accessibilityDescription:nil]];
    _play.symbolConfiguration=[NSImageSymbolConfiguration configurationWithPointSize:23 weight:NSFontWeightRegular];
    _play.contentTintColor=NSColor.controlAccentColor;
    _open=[NSButton buttonWithTitle:@"" target:target action:@selector(activateRow:)];
    _open.bordered=NO;
    _open.tag=RNOpenHost;
    _open.toolTip=_open.accessibilityLabel=[NSString stringWithFormat:@"Подключиться к %@ · %@",item.title,item.host];
    _info=glyph(@"info.circle",[NSString stringWithFormat:@"Настроить %@ без подключения",item.title],16,target,@selector(activateRow:));
    _info.tag=RNInspectHost;
    _info.accessibilityLabel=[NSString stringWithFormat:@"Параметры %@ · %@",item.title,item.host];
    for (NSView *v in @[_play,_name,_ip,_open,_info]) [self addSubview:v];
    NSMenu *menu=[NSMenu new];
    NSArray *titles=@[@"Подключиться",@"Параметры",@"Изменить имя и адрес…",
                      item.favorite ? @"Убрать из избранного" : @"В избранное",@"Убрать из списка…"];
    for (NSInteger tag=RNOpenHost;tag<=RNRemoveHost;tag++) {
        if (tag==RNEditHost || tag==RNRemoveHost) [menu addItem:NSMenuItem.separatorItem];
        NSMenuItem *command=[menu addItemWithTitle:titles[tag-RNOpenHost] action:@selector(activateRow:) keyEquivalent:@""];
        command.tag=tag;
        command.representedObject=item;
        command.target=target;
    }
    _open.menu=menu;
    return self;
}
- (void)layout {
    [super layout];
    CGFloat w=self.bounds.size.width;
    BOOL compact=w<204;
    CGFloat x=compact ? 32 : 44;
    _play.frame=compact ? NSMakeRect(5,27,20,19) : NSMakeRect(9,13,28,28);
    _play.imageScaling=NSImageScaleProportionallyDown;
    _name.frame=NSMakeRect(x,27,MAX(0,w-x-36),19);
    _ip.frame=NSMakeRect(compact ? 6 : x,9,MAX(0,w-(compact ? 39 : x+38)),16);
    _open.frame=NSMakeRect(0,0,w-35,54);
    _info.frame=NSMakeRect(w-35,10,32,34);
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_tracking) [self removeTrackingArea:_tracking];
    _tracking=[[NSTrackingArea alloc] initWithRect:NSZeroRect options:NSTrackingMouseEnteredAndExited|
        NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}
- (void)mouseEntered:(NSEvent *)event { _hover=YES; self.needsDisplay=YES; }
- (void)mouseExited:(NSEvent *)event { _hover=NO; self.needsDisplay=YES; }
- (void)setCurrent:(BOOL)current { _current=current; self.needsDisplay=YES; }
- (void)drawRect:(NSRect)dirty {
    if (!_current && !(_hover && _open.enabled)) return;
    [(_current ? [NSColor.controlAccentColor colorWithAlphaComponent:.16] : [NSColor.labelColor colorWithAlphaComponent:.05]) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:self.bounds xRadius:11 yRadius:11] fill];
}
@end

@implementation RNConnectionSidebar {
    NSArray<PRConnection *> *_items;
    NSString *_host;
    NSButton *_add;
    NSTextField *_heading,*_empty;
    NSSearchField *_search;
    NSScrollView *_scroll;
    RNConnectionDocument *_list;
}
- (BOOL)isFlipped { return YES; }
- (instancetype)initWithFrame:(NSRect)frame {
    if (!(self=[super initWithFrame:frame])) return nil;
    _enabled=YES;
    _heading=caption(@"Подключения",18,NSFontWeightBold,NSColor.labelColor);
    _add=glyph(@"plus.circle.fill",@"Добавить подключение  ⌘N",20,self,@selector(add:));
    _search=[NSSearchField new];
    _search.placeholderString=@"Имя или IP-адрес";
    _search.accessibilityLabel=@"Поиск подключений";
    _search.delegate=self;
    _search.controlSize=NSControlSizeLarge;
    _scroll=[NSScrollView new];
    _scroll.hasVerticalScroller=YES;
    _scroll.autohidesScrollers=YES;
    _scroll.drawsBackground=NO;
    _list=[RNConnectionDocument new];
    _scroll.documentView=_list;
    _empty=[NSTextField wrappingLabelWithString:@""];
    _empty.alignment=NSTextAlignmentCenter;
    _empty.font=[NSFont systemFontOfSize:13];
    _empty.textColor=NSColor.secondaryLabelColor;
    for (NSView *v in @[_heading,_add,_search,_scroll,_empty]) [self addSubview:v];
    return self;
}
- (void)drawRect:(NSRect)dirty {
    [[NSColor.labelColor colorWithAlphaComponent:.035] setFill]; NSRectFill(self.bounds);
    [NSColor.separatorColor setFill]; NSRectFill(NSMakeRect(self.bounds.size.width-1,0,1,self.bounds.size.height));
}
- (void)layout {
    [super layout];
    CGFloat w=self.bounds.size.width,h=self.bounds.size.height;
    _heading.font=[NSFont systemFontOfSize:w<210 ? 15 : 18 weight:NSFontWeightBold];
    _heading.frame=NSMakeRect(17,24,w-60,26);
    _add.frame=NSMakeRect(w-46,16,38,38);
    _search.frame=NSMakeRect(13,61,w-26,32);
    _scroll.frame=NSMakeRect(0,106,w-1,MAX(0,h-116-(_deviceButton ? 50 : 0)));
    _deviceButton.frame=NSMakeRect(10,h-44,w-20,34);
    _empty.frame=NSMakeRect(15,142,w-30,105);
    CGFloat y=0,width=_scroll.contentSize.width;
    for (NSView *view in _list.subviews) {
        if ([view isKindOfClass:RNConnectionRow.class]) {
            view.frame=NSMakeRect(10,y,MAX(0,width-20),54);
            y+=58;
        } else {
            view.frame=NSMakeRect(19,y+8,MAX(0,width-38),18);
            y+=31;
        }
    }
    _list.frame=NSMakeRect(0,0,width,MAX(y,_scroll.contentSize.height));
}
- (void)setDeviceButton:(NSButton *)button {
    [_deviceButton removeFromSuperview];
    _deviceButton=button;
    if (button) [self addSubview:button];
    self.needsLayout=YES;
}
- (void)reload:(NSArray<PRConnection *> *)items {
    _items=[items copy];
    [self filter];
}
- (void)filter {
    NSString *text=[_search.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    _list.subviews=@[];
    for (int favorite=1;favorite>=0;favorite--) {
        BOOL header=NO;
        for (PRConnection *item in _items) {
            if (item.favorite!=favorite) continue;
            if (text.length && ![item.title localizedCaseInsensitiveContainsString:text] && ![item.host containsString:text]) continue;
            if (!header) {
                [_list addSubview:caption(favorite ? @"Избранное" : @"Сохранённые",12,NSFontWeightSemibold,NSColor.secondaryLabelColor)];
                header=YES;
            }
            RNConnectionRow *row=[[RNConnectionRow alloc] initWithItem:item target:self];
            row.current=[item.host isEqual:_host];
            row.info.enabled=row.open.enabled=_enabled;
            [_list addSubview:row];
        }
    }
    _empty.hidden=_list.subviews.count>0;
    _empty.stringValue=_items.count ? @"Ничего не найдено" : @"Нажмите «+», чтобы сохранить адрес RM10. После первого сеанса он появится здесь автоматически.";
    self.needsLayout=YES;
}
- (void)highlight:(NSString *)host {
    _host=[host copy];
    for (RNConnectionRow *v in _list.subviews) if ([v isKindOfClass:RNConnectionRow.class])
        v.current=[v.entry.host isEqual:host];
}
- (void)reveal:(NSString *)host {
    if (_search.stringValue.length) {
        _search.stringValue=@"";
        [self filter];
    }
    [self layoutSubtreeIfNeeded];
    for (RNConnectionRow *row in _list.subviews)
        if ([row isKindOfClass:RNConnectionRow.class] && [row.entry.host isEqual:host])
            [row scrollRectToVisible:row.bounds];
}
- (void)setEnabled:(BOOL)enabled {
    _enabled=_add.enabled=_search.enabled=enabled;
    for (RNConnectionRow *v in _list.subviews) if ([v isKindOfClass:RNConnectionRow.class])
        v.info.enabled=v.open.enabled=enabled;
}
- (void)controlTextDidChange:(NSNotification *)note {
    [self filter];
    [_list scrollPoint:NSZeroPoint];
}
- (BOOL)control:(NSControl *)control textView:(NSTextView *)textView doCommandBySelector:(SEL)command {
    // Return in the filter must never fall through to the window's default action.
    if (command!=@selector(insertNewline:)) return NO;
    for (RNConnectionRow *row in _list.subviews) if ([row isKindOfClass:RNConnectionRow.class]) {
        [self.window makeFirstResponder:row.info];
        [row scrollRectToVisible:row.bounds];
        break;
    }
    return YES;
}
- (void)focusSearch { [self.window makeFirstResponder:_search]; }
- (void)add:(id)sender { if (_enabled && _action) _action(RNAddHost,nil); }
- (BOOL)validateMenuItem:(NSMenuItem *)item { return _enabled; }
- (void)activateRow:(id)sender {
    if (!_enabled || !_action) return;
    RNConnectionRow *row=[sender isKindOfClass:NSButton.class] ? (RNConnectionRow *)[sender superview] : nil;
    PRConnection *item=row ? row.entry : [sender representedObject];
    _action([sender tag],item);
}
@end

@implementation RNConnectionEditor {
    NSTextField *_name,*_address,*_message;
    NSButton *_favorite;
    PRConnection *_initial;
}
- (instancetype)initWithConnection:(PRConnection *)item address:(NSString *)ip {
    if (!(self=[super init])) return nil;
    _initial=item;
    _alert=[NSAlert new];
    _alert.messageText=item ? @"Изменить подключение" : @"Новое подключение";
    _alert.informativeText=item ? @"У каждого IP своё сопряжение. Для нового адреса может понадобиться PIN." :
        @"Сохраните локальный адрес RM10. Подключиться можно позже.";
    [_alert addButtonWithTitle:@"Сохранить"];
    [_alert addButtonWithTitle:@"Отмена"].keyEquivalent=@"\e";
    if (item) [_alert addButtonWithTitle:@"Убрать из списка…"].hasDestructiveAction=YES;
    NSView *form=[[NSView alloc] initWithFrame:NSMakeRect(0,0,342,212)];
    NSTextField *name=caption(@"Название",13,NSFontWeightMedium,NSColor.labelColor);
    name.frame=NSMakeRect(1,192,340,19);
    NSTextField *address=caption(@"IP-адрес RM10",13,NSFontWeightMedium,NSColor.labelColor);
    address.frame=NSMakeRect(1,127,340,19);
    _name=[NSTextField textFieldWithString:item.name ?: @""];
    _name.placeholderString=@"Рабочий стол";
    _name.accessibilityLabel=name.stringValue;
    _name.frame=NSMakeRect(0,155,342,31);
    _address=[NSTextField textFieldWithString:item.host ?: ip ?: @""];
    _address.placeholderString=@"192.168.1.10";
    _address.accessibilityLabel=address.stringValue;
    _address.frame=NSMakeRect(0,90,342,31);
    for (NSTextField *field in @[_name,_address]) {
        field.bezelStyle=NSTextFieldRoundedBezel;
        field.controlSize=NSControlSizeLarge;
        field.cell.usesSingleLineMode=YES;
    }
    _favorite=[NSButton checkboxWithTitle:@"В избранном" target:nil action:nil];
    _favorite.state=item.favorite;
    _favorite.frame=NSMakeRect(0,51,340,28);
    _message=[NSTextField wrappingLabelWithString:@""];
    _message.textColor=NSColor.systemRedColor;
    _message.frame=NSMakeRect(0,0,342,46);
    for (NSView *v in @[name,_name,address,_address,_favorite,_message]) [form addSubview:v];
    _alert.accessoryView=form;
    _alert.window.initialFirstResponder=_name;
    _name.nextKeyView=_address;
    _address.nextKeyView=_favorite;
    return self;
}
- (PRConnection *)draft {
    PRConnection *item=[_initial copy] ?: [[PRConnection alloc] initWithHost:@""];
    item.name=_name.stringValue;
    item.host=_address.stringValue;
    item.favorite=_favorite.state==NSControlStateValueOn;
    return item;
}
- (void)showError:(NSString *)message {
    _message.stringValue=message;
    _alert.window.initialFirstResponder=_name.stringValue.length>80 ? _name : _address;
}
@end
