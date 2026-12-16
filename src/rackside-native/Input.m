// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"
#import "Surface.h"
#include <Carbon/Carbon.h>

// Physical Apple key codes -> Windows virtual keys. The HDMI host selects its
// own keyboard layout. Command stays local so Cmd-Tab and Cmd-Q always work.
static const uint8_t vk[128]={
    [0]='A',[1]='S',[2]='D',[3]='F',[4]='H',[5]='G',[6]='Z',[7]='X',[8]='C',[9]='V',
    [10]=0xe2,[11]='B',[12]='Q',[13]='W',[14]='E',[15]='R',[16]='Y',[17]='T',
    [18]='1',[19]='2',[20]='3',[21]='4',[22]='6',[23]='5',[24]=0xbb,[25]='9',
    [26]='7',[27]=0xbd,[28]='8',[29]='0',[30]=0xdd,[31]='O',[32]='U',[33]=0xdb,
    [34]='I',[35]='P',[36]=0x0d,[37]='L',[38]='J',[39]=0xde,[40]='K',[41]=0xba,
    [42]=0xdc,[43]=0xbc,[44]=0xbf,[45]='N',[46]='M',[47]=0xbe,[48]=9,[49]=32,
    [50]=0xc0,[51]=8,[53]=0x1b,[56]=0xa0,[57]=0x14,[58]=0xa4,[59]=0xa2,
    [60]=0xa1,[61]=0xa5,[62]=0xa3,[65]=0x6e,[67]=0x6a,[69]=0x6b,[71]=0x90,
    [75]=0x6f,[76]=13,[78]=0x6d,[82]=0x60,[83]=0x61,[84]=0x62,[85]=0x63,
    [86]=0x64,[87]=0x65,[88]=0x66,[89]=0x67,[91]=0x68,[92]=0x69,
    [96]=0x74,[97]=0x75,[98]=0x76,[99]=0x72,[100]=0x77,[101]=0x78,[103]=0x7a,
    [109]=0x79,[111]=0x7b,[114]=0x2d,[115]=0x24,[116]=0x21,[117]=0x2e,
    [118]=0x73,[119]=0x23,[120]=0x71,[121]=0x22,[122]=0x70,[123]=0x25,[124]=0x27,
    [125]=0x28,[126]=0x26
};
static char modifiers(NSEventModifierFlags f) {
    return ((f&NSEventModifierFlagShift)?MODIFIER_SHIFT:0) |
           ((f&NSEventModifierFlagControl)?MODIFIER_CTRL:0) |
           ((f&NSEventModifierFlagOption)?MODIFIER_ALT:0);
}
static void sendKey(unsigned k,bool down,char flags) {
    LiSendKeyboardEvent((short)(0x8000|vk[k]),down?KEY_ACTION_DOWN:KEY_ACTION_UP,flags);
}
@implementation Screen {
    BOOL _keys[128], _buttons[6];
    double _dx,_dy;
}
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)resignFirstResponder { [self releaseAll]; return YES; }
- (void)setForwarding:(BOOL)forwarding {
    if (!forwarding) [self releaseAll];
    _forwarding=forwarding;
}
- (void)releaseAll {
    for (unsigned i=0;i<128;i++) if (_keys[i]) { sendKey(i,false,0); _keys[i]=NO; }
    for (unsigned i=1;i<=5;i++) if (_buttons[i]) {
        LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,i); _buttons[i]=NO;
    }
    _dx=_dy=0;
}
- (BOOL)active {
    return _forwarding && self.window.isKeyWindow && self.window.firstResponder==self &&
           NSApp.active && !atomic_load(&stopping);
}
- (void)keyDown:(NSEvent *)e {
    unsigned k=e.keyCode;
    if (![self active] || e.isARepeat || (e.modifierFlags&NSEventModifierFlagCommand) ||
        k>=128 || !vk[k] || _keys[k]) return;
    sendKey(k,true,modifiers(e.modifierFlags)); _keys[k]=YES;
}
- (void)keyUp:(NSEvent *)e {
    unsigned k=e.keyCode;
    if (k<128 && _keys[k]) { sendKey(k,false,modifiers(e.modifierFlags)); _keys[k]=NO; }
}
- (void)flagsChanged:(NSEvent *)e {
    if (![self active]) return;
    unsigned k=e.keyCode;
    NSEventModifierFlags f=e.modifierFlags,flag;
    if (f&NSEventModifierFlagCommand) { [self releaseAll]; return; }
    switch(k) {
        case 56:case 60:flag=NSEventModifierFlagShift; break;
        case 58:case 61:flag=NSEventModifierFlagOption; break;
        case 59:case 62:flag=NSEventModifierFlagControl; break;
        case 57:sendKey(k,true,0);sendKey(k,false,0);return;
        default:return;
    }
    BOOL down=(f&flag) && !_keys[k];
    if (_keys[k]!=down) { sendKey(k,down,modifiers(f)); _keys[k]=down; }
}
- (BOOL)position:(NSEvent *)e {
    if (![self active]) return NO;
    NSPoint p=[self convertPoint:e.locationInWindow fromView:nil];
    int x,y;
    CGSize size=self.videoSize;
    if (!RNMouseInFrame(p,RNFitRect(self.bounds,size),size,&x,&y)) return NO;
    LiSendMousePositionEvent(x,y,(short)size.width,(short)size.height);
    return YES;
}
- (void)button:(NSEvent *)e down:(BOOL)down {
    static const int map[]={BUTTON_LEFT,BUTTON_RIGHT,BUTTON_MIDDLE,BUTTON_X1,BUTTON_X2};
    if (e.buttonNumber<0 || e.buttonNumber>=5) return;
    int b=map[e.buttonNumber];
    if (down && _forwarding) [self.window makeFirstResponder:self];
    if (![self position:e] && down) return;
    if (_buttons[b]==down) return;
    _buttons[b]=down;
    LiSendMouseButtonEvent(down?BUTTON_ACTION_PRESS:BUTTON_ACTION_RELEASE,b);
}
- (void)mouseDown:(NSEvent *)e { [self button:e down:YES]; }
- (void)rightMouseDown:(NSEvent *)e { [self button:e down:YES]; }
- (void)otherMouseDown:(NSEvent *)e { [self button:e down:YES]; }
- (void)mouseUp:(NSEvent *)e { [self button:e down:NO]; }
- (void)rightMouseUp:(NSEvent *)e { [self button:e down:NO]; }
- (void)otherMouseUp:(NSEvent *)e { [self button:e down:NO]; }
- (void)mouseMoved:(NSEvent *)e { [self position:e]; }
- (void)mouseDragged:(NSEvent *)e { [self position:e]; }
- (void)rightMouseDragged:(NSEvent *)e { [self position:e]; }
- (void)otherMouseDragged:(NSEvent *)e { [self position:e]; }
- (void)scrollWheel:(NSEvent *)e {
    if (![self position:e]) return;
    double scale=e.hasPreciseScrollingDeltas?3:120;
    _dx+=scale*e.scrollingDeltaX; _dy+=scale*e.scrollingDeltaY;
    int x=(int)fmax(-32767,fmin(32767,_dx)),y=(int)fmax(-32767,fmin(32767,_dy));
    if (x) { LiSendHighResHScrollEvent(x); _dx-=x; }
    if (y) { LiSendHighResScrollEvent(y); _dy-=y; }
}
@end
