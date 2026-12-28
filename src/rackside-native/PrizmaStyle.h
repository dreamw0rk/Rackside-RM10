// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>

// Mac-only chrome. The decorative monitor is drawn from vectors, never
// from a session, an image cache, the clipboard, or a saved thumbnail.
NSColor *PZInk(void);
NSColor *PZSecondary(void);
NSColor *PZPaper(void);
NSColor *PZBackground(void);
NSColor *PZAccent(void);
NSColor *PZPair(unsigned light,unsigned dark);
NSColor *PZLine(void);
BOOL PZDark(NSAppearance *appearance);
void PZFill(NSRect rect,CGFloat radius,NSColor *color);
void PZOutline(NSRect rect,CGFloat radius,NSColor *color);
void PZDivider(CGFloat x,CGFloat y,CGFloat width);
void PZCard(NSRect rect,CGFloat radius,NSColor *color);
void PZSidebarSurface(NSRect rect);
NSTextField *PZLabel(NSView *view,NSString *title,CGFloat size,CGFloat weight,NSColor *color);
NSImageView *PZSymbol(NSView *view,NSString *name,CGFloat size,NSColor *color);
NSImage *PZAppIcon(void);
void PZDrawWallpaper(NSRect rect,int theme,CGFloat radius);

@interface PZMonitorView : NSView
@property(nonatomic) NSUInteger style;
@property(nonatomic) BOOL small;
@property(nonatomic) BOOL hovered;
@end

@interface PZSurface : NSView
@property(nonatomic,strong) NSColor *fill;
@property(nonatomic) CGFloat radius;
@property(nonatomic,copy) NSArray<NSNumber *> *rules;
@property(nonatomic) CGFloat inset;
@property(nonatomic) BOOL outline;
@property(nonatomic) BOOL splitLastRow;
@end

// NSButton continues to supply target/action, keyboard focus and AX.
typedef NS_ENUM(NSInteger,PZButtonStyle) {
    PZPrimary, PZSecondaryAction, PZPlain, PZRow, PZCompact, PZTab, PZIcon
};
@interface PZButton : NSButton
@property(nonatomic) PZButtonStyle design;
@property(nonatomic,copy) NSString *glyph;
@property(nonatomic,copy) NSString *trailing;
@property(nonatomic,copy) NSString *leadingLabel;
@property(nonatomic,copy) NSString *shortcut;
@property(nonatomic) BOOL selected;
@property(nonatomic) BOOL centered;
@property(nonatomic) CGFloat symbolSize;
@property(nonatomic) CGFloat padding;
@end
PZButton *PZAction(NSView *parent, id target, SEL selector, NSString *title, NSString *symbol, PZButtonStyle style);


@interface PZAddressField : NSTextField
@property(nonatomic) BOOL emphasizesEntry;
@end
@interface PZReadout : NSTextField
@end
NSString *PZNetworkIcon(NSString *route);
