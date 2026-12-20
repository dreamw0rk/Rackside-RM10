// SPDX-License-Identifier: GPL-3.0-or-later
#import "RemoteInput.h"
#import "InputState.h"
#import <GameController/GameController.h>
#include <Limelight.h>

// Use named keys, without assuming that GCKeyCode values follow USB HID.
// Keep Command shortcuts on the iPhone/iPad.
static unsigned keyCode(GCKeyCode c) {
#define MAP(k,v) if (c==GCKeyCode##k) return v
    if (c>=GCKeyCodeKeyA && c<=GCKeyCodeKeyZ) return 'A'+(unsigned)(c-GCKeyCodeKeyA);
    if (c>=GCKeyCodeOne && c<=GCKeyCodeNine) return '1'+(unsigned)(c-GCKeyCodeOne);
    if (c>=GCKeyCodeF1 && c<=GCKeyCodeF12) return 0x70+(unsigned)(c-GCKeyCodeF1);
    if (c>=GCKeyCodeKeypad1 && c<=GCKeyCodeKeypad9) return 0x61+(unsigned)(c-GCKeyCodeKeypad1);
    MAP(Zero,'0'); MAP(ReturnOrEnter,13); MAP(Escape,27); MAP(DeleteOrBackspace,8);
    MAP(Tab,9); MAP(Spacebar,32); MAP(Hyphen,0xbd); MAP(EqualSign,0xbb); MAP(OpenBracket,0xdb);
    MAP(CloseBracket,0xdd); MAP(Backslash,0xdc); MAP(Semicolon,0xba); MAP(Quote,0xde);
    MAP(GraveAccentAndTilde,0xc0); MAP(Comma,0xbc); MAP(Period,0xbe); MAP(Slash,0xbf);
    MAP(CapsLock,20); MAP(Insert,45); MAP(Home,36); MAP(PageUp,33); MAP(DeleteForward,46);
    MAP(End,35); MAP(PageDown,34); MAP(RightArrow,39); MAP(LeftArrow,37);
    MAP(DownArrow,40); MAP(UpArrow,38); MAP(LeftControl,0xa2); MAP(RightControl,0xa3);
    MAP(LeftAlt,0xa4); MAP(RightAlt,0xa5); MAP(LeftShift,0xa0); MAP(RightShift,0xa1);
    MAP(KeypadNumLock,0x90); MAP(Keypad0,0x60); MAP(KeypadSlash,0x6f); MAP(KeypadPlus,0x6b);
    MAP(KeypadPeriod,0x6e); MAP(KeypadAsterisk,0x6a); MAP(KeypadHyphen,0x6d);
    MAP(KeypadEnter,13); MAP(NonUSBackslash,0xe2); MAP(Application,0x5d);
#undef MAP
    return 0;
}
@implementation RemoteInput {
    PRInputState _state;
    GCKeyboardInput *_keyboard;
    GCMouseInput *_mouse;
    unsigned _local;
    BOOL _test;
    PRProbe _probe;
    uint64_t _generation;
    CGPoint _anchor;
    BOOL _dragging;
    PRPairGesture *_pair;
    CGPoint _panOrigin;
}
- (instancetype)initWithPad:(UIView *)pad localTest:(BOOL)test {
    if (!(self=[super init])) return nil;
    _test=test;
    _probe=(PRProbe){.x=.5,.y=.5};
    NSNotificationCenter *nc=NSNotificationCenter.defaultCenter;
    for (NSString *name in @[GCKeyboardDidConnectNotification,GCKeyboardDidDisconnectNotification,
                             GCMouseDidConnectNotification,GCMouseDidDisconnectNotification])
        [nc addObserver:self selector:@selector(devices:) name:name object:nil];
    UITapGestureRecognizer *left=[[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(tap:)];
    UITapGestureRecognizer *right=[[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(tap:)];
    right.numberOfTouchesRequired=2;
    [left requireGestureRecognizerToFail:right];
    UILongPressGestureRecognizer *hold=[[UILongPressGestureRecognizer alloc] initWithTarget:self action:@selector(hold:)];
    hold.minimumPressDuration=.36;
    hold.allowableMovement=10;
    UIPanGestureRecognizer *move=[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(pan:)];
    move.maximumNumberOfTouches=1;
    _pair=[[PRPairGesture alloc] initWithTarget:self action:@selector(pair:)];
    [right requireGestureRecognizerToFail:_pair];
    pad.multipleTouchEnabled=YES;
    for (UIGestureRecognizer *g in @[left,right,move,hold,_pair]) {
        g.allowedTouchTypes=@[@(UITouchTypeDirect)];
        [pad addGestureRecognizer:g];
    }
    return self;
}
- (void)reportHardware {
    if (_onHardware) _onHardware(GCKeyboard.coalescedKeyboard!=nil,GCMouse.mice.count>0);
}
- (BOOL)inspect:(PREvent)event a:(int)a b:(int)b {
    if (!_test) return NO;
    PRInspect(&_probe,event,a,b,PRModifiers(&_state));
    if (_onProbe) _onProbe(_probe);
    return YES;
}
- (void)key:(unsigned)vk down:(BOOL)down {
    if (_enabled && PRTransition(_state.keys,256,vk,down) && ![self inspect:PRKey a:0 b:down])
        LiSendKeyboardEvent((short)(0x8000|vk),down?KEY_ACTION_DOWN:KEY_ACTION_UP,(char)PRModifiers(&_state));
}
- (BOOL)button:(unsigned)button down:(BOOL)down {
    if (!_enabled || !PRTransition(_state.buttons,6,button,down)) return NO;
    if ([self inspect:PRButton a:button b:down]) return YES;
    int action=down?BUTTON_ACTION_PRESS:BUTTON_ACTION_RELEASE;
    if (!LiSendMouseButtonEvent(action,(int)button)) return YES;
    if (!down && !LiSendMouseButtonEvent(action,(int)button)) return YES;
    _state.buttons[button]=!down;
    return NO;
}
- (void)setDirectTouch:(BOOL)direct {
    if (_directTouch==direct) return;
    if (_dragging) [self button:BUTTON_LEFT down:NO];
    _dragging=NO;
    _directTouch=direct;
}
- (BOOL)position:(CGPoint)location dragging:(BOOL)dragging {
    if (!_enabled || !_directTouch || !_targetAt) return NO;
    PRPointerTarget p=_targetAt(location,dragging);
    if (!p.width || !p.height) return NO;
    if (_test) {
        _probe.x=(double)p.x/(p.width-1);
        _probe.y=(double)p.y/(p.height-1);
        _probe.moves++;
        if (_onProbe) _onProbe(_probe);
        return YES;
    }
    // The common library subtracts one from each reference dimension.
    // A button event closes the move batch, preserving position -> click.
    return !LiSendMousePositionEvent(p.x,p.y,p.width,p.height);
}
- (void)releaseAll {
    for (int i=1;i<256;i++) if (_state.keys[i]) [self key:i down:NO];
    for (int i=1;i<6;i++) if (_state.buttons[i]) [self button:i down:NO];
    _dragging=NO;
    _state=(PRInputState){0};
    _local=0;
}
- (void)moveX:(double)x y:(double)y {
    if (!_enabled) return;
    short dx=PRDelta(&_state.x,x), dy=PRDelta(&_state.y,y);
    if ((dx || dy) && ![self inspect:PRMove a:dx b:dy]) LiSendMouseMoveEvent(dx,dy);
}
- (void)wheel:(double)value {
    if (!_enabled) return;
    short v=PRDelta(&_state.scroll,value);
    if (v && ![self inspect:PRWheel a:v b:0]) LiSendHighResScrollEvent(v);
}
- (void)hwheel:(double)value {
    if (!_enabled) return;
    short h=PRDelta(&_state.scrollX,value);
    if (h && ![self inspect:PRWheel a:h b:0]) LiSendHighResHScrollEvent(h);
}
- (BOOL)stroke:(PRStroke)stroke {
    // Don't release a physical key or combine it accidentally with a soft key.
    if (!_enabled || _local || _dragging) return NO;
    for (unsigned i=1;i<256;i++) if (_state.keys[i]) return NO;
    return PRSendStroke(stroke,^BOOL(uint8_t vk,BOOL down,uint8_t mods){
        if (self->_test) {
            PRInspect(&self->_probe,PRKey,0,down,mods);
            if (self.onProbe) self.onProbe(self->_probe);
            return YES;
        }
        return LiSendKeyboardEvent((short)(0x8000|vk),down?KEY_ACTION_DOWN:KEY_ACTION_UP,(char)mods)==0;
    });
}
- (void)setMagnified:(BOOL)value {
    _magnified=value;
    _pair.magnified=value;
}
- (void)pair:(PRPairGesture *)g {
    BOOL start=g.state==UIGestureRecognizerStateBegan;
    if (!start && g.state!=UIGestureRecognizerStateChanged) return;
    if (g.intent==PRWheelDrag) [self wheel:4*g.wheel];
    else if (_onTransform) _onTransform(start,g.anchor,g.centre,g.factor);
}
- (void)pan:(UIPanGestureRecognizer *)g {
    BOOL start=g.state==UIGestureRecognizerStateBegan;
    if (!start && g.state!=UIGestureRecognizerStateChanged) return;
    if (!_enabled && _magnified && _onTransform) {
        CGPoint p=[g locationInView:g.view];
        if (start) _panOrigin=p;
        _onTransform(start,_panOrigin,p,1);
        return;
    }
    CGPoint delta=[g translationInView:g.view];
    [g setTranslation:CGPointZero inView:g.view];
    if (g.numberOfTouches!=1) return;
    if (_directTouch) [self position:[g locationInView:g.view] dragging:NO];
    else if (!start) [self moveX:2*delta.x y:2*delta.y];
}
- (void)hold:(UILongPressGestureRecognizer *)g {
    CGPoint position=[g locationInView:g.view];
    if (g.state==UIGestureRecognizerStateBegan && _enabled && !_state.buttons[BUTTON_LEFT]) {
        if (_directTouch && ![self position:position dragging:NO]) return;
        _anchor=position;
        _dragging=[self button:BUTTON_LEFT down:YES];
    } else if (_dragging && g.state==UIGestureRecognizerStateChanged) {
        if (_directTouch) [self position:position dragging:YES];
        else [self moveX:2*(position.x-_anchor.x) y:2*(position.y-_anchor.y)];
        _anchor=position;
    } else if (_dragging) {
        _dragging=NO;
        if (_directTouch && g.state==UIGestureRecognizerStateEnded)
            [self position:position dragging:YES];
        [self button:BUTTON_LEFT down:NO];
    }
}
- (void)tap:(UITapGestureRecognizer *)g {
    if (!_enabled || _dragging || g.state!=UIGestureRecognizerStateEnded) return;
    unsigned n=g.numberOfTouchesRequired==2 ? BUTTON_RIGHT : BUTTON_LEFT;
    if (_state.buttons[n]) return;
    // Never click at the previous cursor if the point is outside the
    // current frame, the display is changing, or the input queue is full.
    if (_directTouch && ![self position:[g locationInView:g.view] dragging:NO]) return;
    if ([self button:n down:YES]) [self button:n down:NO];
}
- (void)devices:(NSNotification *)note {
    dispatch_async(dispatch_get_main_queue(),^{ if (self.enabled) [self bind]; [self reportHardware]; });
}
- (void)detach {
    _generation++;
    [self releaseAll];
    _keyboard.keyChangedHandler=nil;
    _mouse.mouseMovedHandler=nil;
    _mouse.scroll.valueChangedHandler=nil;
    _mouse.leftButton.pressedChangedHandler=nil;
    _mouse.middleButton.pressedChangedHandler=nil;
    _mouse.rightButton.pressedChangedHandler=nil;
    _keyboard=nil;
    _mouse=nil;
}
- (void)setEnabled:(BOOL)enabled {
    if (enabled==_enabled) return;
    if (!enabled) [self detach];
    _enabled=enabled;
    if (enabled) [self bind];
}
- (void)bind {
    [self detach];
    uint64_t generation=_generation;
    __weak RemoteInput *owner=self;
    GCKeyboard *keys=GCKeyboard.coalescedKeyboard;
    keys.handlerQueue=dispatch_get_main_queue();
    _keyboard=keys.keyboardInput;
    _keyboard.keyChangedHandler=^(GCKeyboardInput *k,GCDeviceButtonInput *key,GCKeyCode code,BOOL pressed){
        RemoteInput *s=owner;
        if (!s || generation!=s->_generation || k!=s->_keyboard) return;
        if (code==GCKeyCodeLeftGUI || code==GCKeyCodeRightGUI) {
            unsigned bit=code==GCKeyCodeLeftGUI?1:2;
            if (pressed) s->_local|=bit;
            else s->_local&=~bit;
        } else if (!pressed || !s->_local) [s key:keyCode(code) down:pressed];
    };
    GCMouse *m=GCMouse.current ?: GCMouse.mice.firstObject;
    m.handlerQueue=dispatch_get_main_queue();
    _mouse=m.mouseInput;
    _mouse.mouseMovedHandler=^(GCMouseInput *mouse,float dx,float dy){
        RemoteInput *s=owner;
        if (!s || generation!=s->_generation) return;
        [s moveX:dx y:-dy];
    };
    _mouse.scroll.valueChangedHandler=^(GCControllerDirectionPad *pad,float x,float y){
        RemoteInput *s=owner;
        if (!s || generation!=s->_generation) return;
        [s hwheel:120*x];
        [s wheel:120*y];
    };
    for (unsigned n=1;n<=3;n++) {
        GCControllerButtonInput *b=n==BUTTON_LEFT?_mouse.leftButton:n==BUTTON_RIGHT?_mouse.rightButton:_mouse.middleButton;
        b.pressedChangedHandler=^(GCControllerButtonInput *button,float value,BOOL down){
            RemoteInput *s=owner;
            if (!s || generation!=s->_generation) return;
            [s button:n down:down];
        };
    }
}
@end
