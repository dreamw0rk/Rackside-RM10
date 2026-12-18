// SPDX-License-Identifier: GPL-3.0-or-later
// This fixture only exercises the window delegate. It cannot create a
// physical display, enter a Space, order a window or open a connection.
@interface DisplayFixture : NSObject
@property NSRect visibleFrame;
@property(copy) NSString *localizedName;
@end
@implementation DisplayFixture
@end
static DisplayFixture *fixtureLeft,*fixtureRight;
static NSArray *testDisplays(void) {
    return fixtureLeft?@[fixtureLeft,fixtureRight]:NSScreen.screens;
}
static NSString *testKey(NSScreen *screen){
    if (fixtureLeft && [(id)screen isKindOfClass:DisplayFixture.class]) return screen.localizedName;
    return RNDisplayKey(screen);
}
static NSScreen *testFind(NSString *key) {
    if (fixtureLeft) for (NSScreen *s in testDisplays())
        if ([testKey(s) isEqual:key]) return s;
    return RNFindDisplay(key);
}
@interface WindowFixture : NSObject
@property NSRect frame;
@property NSWindowStyleMask styleMask;
@property(strong) NSScreen *screen;
@property unsigned switches,moves;
@end
@implementation WindowFixture
- (void)setFrame:(NSRect)rect display:(BOOL)show animate:(BOOL)animate {
    _frame=rect;
    _screen=(id)(NSMidX(rect)<0?fixtureLeft:fixtureRight);
    _moves++;
}
- (void)toggleFullScreen:(id)sender {
    _switches++;
    _styleMask^=NSWindowStyleMaskFullScreen;
}
- (BOOL)makeFirstResponder:(NSResponder *)object { return YES; }
@end
