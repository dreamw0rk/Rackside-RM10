// SPDX-License-Identifier: GPL-3.0-or-later
#import "Workspace.h"

// The field editor owns keyboard focus while the user navigates results.
// Draw selection even when NSTableView is not the first responder.
@interface RNChoiceRow : NSTableRowView
@end
@implementation RNChoiceRow
- (void)drawSelectionInRect:(NSRect)dirty {
    if (!self.selected) return;
    [[NSColor.controlAccentColor colorWithAlphaComponent:.20] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(self.bounds,1,0) xRadius:7 yRadius:7] fill];
}
- (NSBackgroundStyle)interiorBackgroundStyle { return NSBackgroundStyleNormal; }
@end

@implementation RNPalette {
    NSSearchField *_search;
    NSTableView *_table;
    NSArray<NSMenuItem *> *_items,*_matches;
    void (^_action)(NSMenuItem *);
    NSTextField *_note;
}
- (instancetype)initWithItems:(NSArray<NSMenuItem *> *)items {
    if (!(self=[super init])) return nil;
    _items=items;
    _panel=[[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,544,363)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
    _panel.title=@"Команды Prizma";
    _panel.releasedWhenClosed=NO;
    _panel.collectionBehavior=NSWindowCollectionBehaviorFullScreenAuxiliary;
    _panel.delegate=self;
    _search=[[NSSearchField alloc] initWithFrame:NSMakeRect(14,311,516,36)];
    _search.controlSize=NSControlSizeLarge;
    _search.font=[NSFont systemFontOfSize:16];
    _search.placeholderString=@"Найти команду, настройку или профиль";
    _search.accessibilityLabel=@"Поиск команды";
    _search.delegate=self;
    [_panel.contentView addSubview:_search];
    _table=[[NSTableView alloc] initWithFrame:NSMakeRect(0,0,516,268)];
    _table.headerView=nil; _table.rowHeight=31;
    _table.style=NSTableViewStyleInset;
    _table.delegate=self; _table.dataSource=self;
    _table.backgroundColor=NSColor.clearColor;
    _table.target=self; _table.doubleAction=@selector(choose:);
    NSTableColumn *col=[[NSTableColumn alloc] initWithIdentifier:@"Commands"];
    col.width=480; [_table addTableColumn:col];
    _table.columnAutoresizingStyle=NSTableViewUniformColumnAutoresizingStyle;
    NSScrollView *scroll=[[NSScrollView alloc] initWithFrame:NSMakeRect(2,36,540,266)];
    scroll.hasVerticalScroller=YES; scroll.drawsBackground=NO; scroll.documentView=_table;
    [_panel.contentView addSubview:scroll];
    _note=[NSTextField labelWithString:@""];
    _note.frame=NSMakeRect(18,9,506,19);
    _note.textColor=NSColor.secondaryLabelColor;
    _note.font=[NSFont systemFontOfSize:12];
    [_panel.contentView addSubview:_note];
    NSButton *ok=[NSButton buttonWithTitle:@"Выполнить" target:self action:@selector(choose:)];
    ok.keyEquivalent=@"\r";
    ok.frame=NSMakeRect(408,4,124,30);
    [_panel.contentView addSubview:ok];
    _panel.initialFirstResponder=_search;
    [self controlTextDidChange:[NSNotification notificationWithName:NSControlTextDidChangeNotification object:_search]];
    return self;
}
- (void)showIn:(NSWindow *)parent action:(void (^)(NSMenuItem *))action {
    _action=[action copy];
    [_panel setFrameOrigin:NSMakePoint(NSMidX(parent.frame)-NSWidth(_panel.frame)/2,NSMidY(parent.frame)-NSHeight(_panel.frame)/2+30)];
    [parent addChildWindow:_panel ordered:NSWindowAbove];
    [_panel makeKeyAndOrderFront:nil];
    [_panel makeFirstResponder:_search];
}
- (void)windowWillClose:(NSNotification *)n {
    [_panel.parentWindow removeChildWindow:_panel];
    _action=nil;
}
- (void)windowDidResignKey:(NSNotification *)n {
    if (_panel.visible && _action) [_panel close];
}
- (void)choose:(id)sender {
    NSInteger row=_table.selectedRow;
    if (row<0 || row>=(NSInteger)_matches.count) { NSBeep(); return; }
    NSMenuItem *item=_matches[row];
    void (^run)(NSMenuItem *)=_action;
    [_panel close];
    if (run) run(item);
}
- (void)controlTextDidChange:(NSNotification *)n {
    NSMutableArray *hits=[NSMutableArray array];
    NSArray *tokens=[_search.stringValue componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceCharacterSet];
    for (NSMenuItem *item in _items) {
        NSString *text=[NSString stringWithFormat:@"%@ %@ %@",item.title,item.menu.title ?: @"",item.toolTip ?: @""];
        BOOL match=YES;
        for (NSString *t in tokens) if (t.length && ![text localizedCaseInsensitiveContainsString:t]) { match=NO; break; }
        if (match) [hits addObject:item];
    }
    _matches=hits;
    [_table reloadData];
    if (hits.count) {
        [_table selectRowIndexes:[NSIndexSet indexSetWithIndex:0] byExtendingSelection:NO];
        [_table scrollRowToVisible:0];
    }
    _note.stringValue=hits.count?@"↑ ↓  Выбрать       ↩  Выполнить       Esc  Закрыть":@"Команд не найдено";
    for (NSView *v in _panel.contentView.subviews)
        if ([v isKindOfClass:NSButton.class]) ((NSButton *)v).enabled=hits.count>0;
}
- (BOOL)control:(NSControl *)control textView:(NSTextView *)tv doCommandBySelector:(SEL)sel {
    if (sel==@selector(cancelOperation:)) { [_panel close]; return YES; }
    if (sel==@selector(insertNewline:)) { [self choose:nil]; return YES; }
    if (sel!=@selector(moveUp:) && sel!=@selector(moveDown:)) return NO;
    if (_matches.count) {
        NSInteger row=_table.selectedRow+(sel==@selector(moveUp:)?-1:1);
        row=MAX(0,MIN(row,(NSInteger)_matches.count-1));
        [_table selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
        [_table scrollRowToVisible:row];
    }
    return YES;
}
- (NSTableRowView *)tableView:(NSTableView *)table rowViewForRow:(NSInteger)row {
    return [[RNChoiceRow alloc] initWithFrame:NSZeroRect];
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)t { return _matches.count; }
- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)col row:(NSInteger)row {
    NSMenuItem *item=_matches[row];
    NSTableCellView *cell=[[NSTableCellView alloc] initWithFrame:NSMakeRect(0,0,col.width,31)];
    NSTextField *title=[NSTextField labelWithString:item.title];
    title.frame=NSMakeRect(10,6,MAX(0,col.width-185),19);
    title.lineBreakMode=NSLineBreakByTruncatingTail;
    [cell addSubview:title]; cell.textField=title;
    NSString *key=item.keyEquivalent.uppercaseString;
    if ([key isEqual:@"\r"]) key=@"↩";
    NSEventModifierFlags f=item.keyEquivalentModifierMask;
    NSString *hint=key.length ? [NSString stringWithFormat:@"%@%@%@%@%@",
        f&NSEventModifierFlagControl?@"⌃":@"",f&NSEventModifierFlagOption?@"⌥":@"",
        f&NSEventModifierFlagShift?@"⇧":@"",f&NSEventModifierFlagCommand?@"⌘":@"",key] : @"";
    NSTextField *group=[NSTextField labelWithString:[NSString stringWithFormat:@"%@%@  %@",
        item.state==NSControlStateValueOn?@"✓  ":@"",item.menu.title ?: @"",hint]];
    group.font=[NSFont systemFontOfSize:12]; group.alignment=NSTextAlignmentRight;
    group.frame=NSMakeRect(col.width-180,6,173,18);
    group.textColor=NSColor.secondaryLabelColor;
    [cell addSubview:group];
    cell.toolTip=item.title;
    return cell;
}
@end

@implementation RNHistory {
    RNSample _ring[300];
    unsigned _head,_count;
    NSTrackingArea *_area;
    BOOL _hover;
    NSPoint _cursor;
}
- (BOOL)isFlipped { return YES; }
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_area) [self removeTrackingArea:_area];
    _area=[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseMoved|NSTrackingMouseEnteredAndExited|NSTrackingActiveInActiveApp|NSTrackingInVisibleRect
        owner:self userInfo:nil];
    [self addTrackingArea:_area];
}
- (void)mouseMoved:(NSEvent *)event {
    _cursor=[self convertPoint:event.locationInWindow fromView:nil];
    _hover=YES;
    self.needsDisplay=YES;
}
- (void)mouseExited:(NSEvent *)event { _hover=NO; self.needsDisplay=YES; }
- (void)append:(RNSample)s {
    _ring[_head]=s; _head=(_head+1)%300; _count=MIN(_count+1,300u);
    self.needsDisplay=YES;
}
- (void)reset { _count=_head=0; self.status=@""; self.needsDisplay=YES; }
- (void)setStatus:(NSString *)status { _status=[status copy]; self.needsDisplay=YES; }
static void caption(NSString *s,CGFloat x,CGFloat y,CGFloat w,CGFloat pts,BOOL bold,NSColor *color) {
    NSFont *font=[NSFont monospacedDigitSystemFontOfSize:pts weight:bold?NSFontWeightSemibold:NSFontWeightRegular];
    [s drawInRect:NSMakeRect(x,y,w,pts+6) withAttributes:@{NSFontAttributeName:font,NSForegroundColorAttributeName:color}];
}
- (void)drawRect:(NSRect)dirty {
    NSArray *names=@[@"RTT",@"Разброс RTT",@"Пропуски кадров",@"Декодер · p95",@"GPU Metal · p95",@"Приём → показ · p95",@"Вход",@"Показ",@"Поток H.265"];
    NSArray *units=@[@"мс",@"мс",@"",@"мс",@"мс",@"мс",@"FPS",@"FPS",@"Мбит/с"];
    NSArray *colors=@[NSColor.systemBlueColor,NSColor.systemOrangeColor,NSColor.systemIndigoColor];
    NSColor *fg=NSColor.labelColor,*sub=NSColor.secondaryLabelColor;
    double now=_count?_ring[(_head+299)%300].time:0;
    double span=60;
    for (unsigned i=0;i<_count;i++) if (now-_ring[i].time>60) span=300;
    CGFloat w=(self.bounds.size.width-56)/3,h=(self.bounds.size.height-112)/3;
    NSString *title=_count?(span>60?@"Последние 5 минут":@"Последняя минута"):@"Ожидание данных сеанса";
    int selected=_count?(int)((_head+299)%300):-1;
    double offset=-1;
    if (_hover && _count && NSPointInRect(_cursor,NSMakeRect(16,47,3*w+24,3*h+24))) {
        CGFloat x=fmod(_cursor.x-16,w+12),y=fmod(_cursor.y-47,h+12);
        if (x>=13 && x<=w-13 && y>=58 && y<=h-8) {
            offset=(x-13)/(w-26);
            double desired=now-span*(1-offset),error=1.05;
            selected=-1;
            for (unsigned j=0;j<_count;j++) {
                double d=fabs(_ring[j].time-desired);
                if (d<error) { selected=(int)j; error=d; }
            }
            title=selected<0?@"Нет данных за эту секунду":
                [NSString stringWithFormat:@"−%.0f с от конца графика",now-_ring[selected].time];
        }
    }
    caption(title,18,14,233,15,YES,fg);
    caption(_status ?: @"",250,16,480,12,NO,sub);
    NSMutableArray *spoken=[NSMutableArray array];
    for (int k=0;k<9;k++) {
        CGFloat x=16+(k%3)*(w+12),y=47+(k/3)*(h+12);
        NSColor *ink=k==2?NSColor.systemRedColor:colors[k/3];
        [NSColor.controlBackgroundColor setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(x,y,w,h) xRadius:12 yRadius:12] fill];
        caption(names[k],x+13,y+10,w-24,13,NO,sub);
        double v=selected>=0?_ring[selected].values[k]:-1;
        NSString *value=v<0?@"—":[NSString stringWithFormat:k==2?@"%.0f%@":@"%.1f %@",v,units[k]];
        caption(value,x+12,y+29,w-24,21,YES,fg);
        [spoken addObject:[NSString stringWithFormat:@"%@ %@",names[k],value]];
        CGFloat baseline=y+h-14,chart=h-80;
        double peak=0;
        for (unsigned i=0;i<_count;i++) if (now-_ring[i].time<=span) peak=MAX(peak,_ring[i].values[k]);
        if (peak>0) caption([NSString stringWithFormat:k==2?@"↑ %.0f":@"↑ %.1f",peak],
            x+w-63,y+35,58,11,NO,sub);
        peak=MAX(peak,1);
        [NSColor.separatorColor setFill];
        if (offset>=0) NSRectFill(NSMakeRect(x+13+offset*(w-26),baseline-chart,1,chart));
        NSRectFill(NSMakeRect(x+13,baseline,w-26,1));
        NSRectFill(NSMakeRect(x+13,baseline-chart,w-26,.5));
        NSBezierPath *line=[NSBezierPath bezierPath]; line.lineWidth=1.7; line.lineJoinStyle=NSLineJoinStyleRound;
        double last=-1;
        CGPoint p=CGPointZero;
        for (unsigned i=0;i<_count;i++) {
            RNSample s=_ring[(_head+300-_count+i)%300];
            if (now-s.time>span || s.values[k]<0) { last=-1; continue; }
            p=CGPointMake(x+w-13-(w-26)*(now-s.time)/span,baseline-chart*s.values[k]/peak);
            if (last<0 || s.time-last>1.8) [line moveToPoint:p]; else [line lineToPoint:p];
            last=s.time;
        }
        [ink setStroke]; [line stroke];
        if (selected>=0 && v>=0) {
            p=CGPointMake(x+w-13-(w-26)*(now-_ring[selected].time)/span,baseline-chart*v/peak);
            [ink setFill]; [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(p.x-2.5,p.y-2.5,5,5)] fill]; }
    }
    caption(@"p95 за секунду    ·    Пропуски по номерам кадров    ·    Пробелы означают отсутствие данных",18,self.bounds.size.height-27,self.bounds.size.width-28,12,NO,sub);
    self.accessibilityLabel=[spoken componentsJoinedByString:@", "];
}
@end
