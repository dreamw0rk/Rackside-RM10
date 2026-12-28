// SPDX-License-Identifier: GPL-3.0-or-later
#import <QuartzCore/QuartzCore.h>
#import "Native.h"
#import "Surface.h"
#import "agent/Input.h"
#include <Carbon/Carbon.h>
#include <IOKit/hidsystem/IOLLEvent.h>

// Physical Apple key codes -> Windows virtual keys. The HDMI host selects its
// own keyboard layout. Only explicitly mapped Command shortcuts can cross.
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
static BOOL sendVK(unsigned code,bool down,char flags) {
    return LiSendKeyboardEvent((short)(0x8000|code),down?KEY_ACTION_DOWN:KEY_ACTION_UP,flags)==0;
}
// Retry a refused key-up once while this same connection is still active.
// A key-down is never repeated, and retries never cross a session boundary.
static BOOL releaseVK(unsigned code,char flags) {
    return sendVK(code,false,flags) || sendVK(code,false,flags);
}
static BOOL sendKey(unsigned k,bool down,char flags) {
    return down ? sendVK(vk[k],true,flags) : releaseVK(vk[k],flags);
}
static BOOL sendButton(int button,BOOL down) {
    if (down) return LiSendMouseButtonEvent(BUTTON_ACTION_PRESS,button)==0;
    return LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,button)==0 ||
           LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,button)==0;
}
@implementation Screen {
    BOOL _keys[128], _buttons[6], _maybeLayout;
    RNTypingPlan *_typingPlan;
    NSTimer *_typingTimer;
    CATextLayer *_typingBadge;
    __weak CATextLayer *_lastBadge;
    NSUInteger _stepIndex,_typed;
    BOOL _changedLayout;
    NSTimeInterval _typingInterval;
    double _dx,_dy;
    RNPoint _lastSent;
    uint64_t _sentAt;
    RNPointerTrail _trail;
    RNMotionHistory _motion;
    RNArrowHistory _arrow;
    uint64_t _lastHover;
    NSTrackingArea *_pointerArea;
}
- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_pointerArea) [self removeTrackingArea:_pointerArea];
    _pointerArea=[[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingActiveInKeyWindow|NSTrackingInVisibleRect|NSTrackingMouseEnteredAndExited
        owner:self userInfo:nil];
    [self addTrackingArea:_pointerArea];
}
- (void)mouseExited:(NSEvent *)event {
    if (event.trackingArea==_pointerArea) [self clearPointer];
    else [super mouseExited:event];
}
- (void)dealloc { [NSEvent setMouseCoalescingEnabled:YES]; }
- (void)syncMouseCoalescing { [NSEvent setMouseCoalescingEnabled:![self active]]; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)becomeFirstResponder {
    BOOL ok=[super becomeFirstResponder];
    [self syncMouseCoalescing];
    return ok;
}
- (BOOL)resignFirstResponder { [self releaseAll]; [self syncMouseCoalescing]; return YES; }
- (void)setForwarding:(BOOL)forwarding {
    if (!forwarding) {
        [self releaseAll];
        self.measurePointer=NO;
    }
    _forwarding=forwarding;
    [self syncMouseCoalescing];
    [self.window invalidateCursorRectsForView:self];
}
- (void)clearPointer {
    _sentAt=0;
    @synchronized(self) {
        RNResetTrail(&_trail);
        _arrow=(RNArrowHistory){0};
        _lastHover=0;
    }
}
- (void)setVideoSize:(CGSize)size {
    if (!CGSizeEqualToSize(size,_videoSize)) {
        [self cancelTyping]; [self clearPointer];
        @synchronized(self) { _motion=(RNMotionHistory){0}; }
    }
    _videoSize=size;
    [self.window invalidateCursorRectsForView:self];
}
- (void)setFastPointer:(BOOL)enabled {
    if (_fastPointer==enabled) return;
    // Start a fresh comparison without synthesizing input or dropping
    // held buttons. Clear the epoch first so old callbacks cannot leak in.
    [self clearPointer];
    @synchronized(self) {
        _fastPointer=enabled;
        _motion=(RNMotionHistory){0};
    }
}
- (void)cursorProbe:(RNArrowLocation)location kind:(RNPointerKind)kind local:(BOOL)local tracking:(BOOL)tracking
             epoch:(uint64_t)epoch arrival:(uint64_t)arrival {
    @synchronized(self) {
        if (_trail.epoch!=epoch || arrival<=_arrow.received || !_localCursor || _agentHasPointer) return;
        RNObservePointer(&_arrow,location,kind,arrival);
        if (tracking && _measurePointer && _motion.checked<UINT_MAX) {
            ++_motion.checked;
            if (local) ++_motion.local;
        }
    }
}
- (void)setMeasurePointer:(BOOL)enabled {
    enabled=enabled && _forwarding && !_agentHasPointer;
    if (_measurePointer==enabled) return;
    @synchronized(self) {
        _measurePointer=enabled;
        _motion=(RNMotionHistory){0};
    }
    [self clearPointer];
}
- (void)setAgentHasPointer:(BOOL)agent {
    if (agent && !_agentHasPointer) self.measurePointer=NO;
    if (_agentHasPointer!=agent) [self clearPointer];
    @synchronized(self) { _agentHasPointer=agent; }
}
- (RNMotionReading)motionReading {
    RNMotionHistory copy;
    @synchronized(self) { copy=_motion; }
    return RNMotionRead(&copy,nowUS());
}
// Called on Metal queues. Do not touch AppKit or retain an image in these methods.
- (void)recordTrip:(RNPointerTrip)trip epoch:(uint64_t)epoch {
    @synchronized(self) {
        if (_measurePointer && _trail.epoch==epoch) RNMotionCommit(&_motion,trip);
    }
}
- (unsigned)pointerTargets:(RNPoint *)out size:(CGSize)size epoch:(uint64_t *)epoch
                   arrival:(uint64_t)arrival timing:(RNPointerBatch *)timing {
    @synchronized(self) {
        *epoch=_trail.epoch;
        uint64_t now=nowUS();
        unsigned count=RNReadTrail(&_trail,out,size.width,size.height,now);
        *timing=(RNPointerBatch){0};
        // Only free manual motion is eligible. Do not relocate during a
        // click, scroll, drag, agent operation, stale frame or idle period.
        timing->cover=count && _localCursor && !_agentHasPointer && _lastHover &&
            now>=_lastHover && now-_lastHover<=130000 &&
            now>=arrival && now-arrival<=130000;
        timing->fast=timing->cover && _fastPointer;
        if (timing->cover && now>=_arrow.received && now-_arrow.received<=RNArrowLifeUS) {
            timing->signature=RNArrowSignature(&_arrow,now);
            timing->priorKind=_arrow.kind;
            timing->reference=_arrow.sample;
        }
        if (_measurePointer) {
            timing->track=count && _motion.lastMotion && now>=_motion.lastMotion &&
                now-_motion.lastMotion<=RNMotionDeadlineUS;
            RNPrepareMotion(timing,&_trail,count,arrival,now);
            if (timing->enabled && _motion.probed<UINT_MAX) _motion.probed++;
        }
        return timing->cover || timing->enabled ? count : 0;
    }
}
- (unsigned)pointerTargets:(RNPoint *)out size:(CGSize)size epoch:(uint64_t *)epoch {
    RNPointerBatch batch;
    return [self pointerTargets:out size:size epoch:epoch arrival:nowUS() timing:&batch];
}
- (void)setLocalCursor:(BOOL)enabled {
    [self clearPointer];
    @synchronized(self) { _localCursor=enabled; }
    [self.window invalidateCursorRectsForView:self];
}
- (NSCursor *)videoCursor {
    // A single video frame owns both the original and any relocated
    // silhouette. Never toggle a second AppKit pointer from GPU callbacks.
    // This transparency is scoped to active video cursor rects only.
    static NSCursor *remote;
    static dispatch_once_t once;
    dispatch_once(&once,^{
        NSImage *image=[NSImage imageWithSize:NSMakeSize(16,16) flipped:NO drawingHandler:^BOOL(NSRect r) {
            NSRectFillUsingOperation(r,NSCompositingOperationClear);
            return YES;
        }];
        remote=[[NSCursor alloc] initWithImage:image hotSpot:NSZeroPoint];
    });
    return remote;
}
- (void)setCursorExclusion:(NSRect)rect {
    if (NSEqualRects(rect,_cursorExclusion)) return;
    [self clearPointer];
    _cursorExclusion=rect;
    [self.window invalidateCursorRectsForView:self];
}
- (void)resetCursorRects {
    if (!_forwarding || self.hidden || !self.window.isKeyWindow) return;
    NSRect fit=NSIntersectionRect(self.visibleRect,RNFitRect(self.bounds,self.videoSize));
    NSRect pieces[4];
    unsigned count=RNCursorRects(fit,_cursorExclusion,pieces);
    for (unsigned i=0;i<count;i++) [self addCursorRect:pieces[i] cursor:self.videoCursor];
}
- (BOOL)isTyping { return _typingPlan!=nil; }
- (void)showTypingStatus:(NSString *)title {
    if (!self.window || !self.layer) return;
    if (!_typingBadge) {
        _typingBadge=[CATextLayer layer];
        _typingBadge.contentsScale=self.window.backingScaleFactor;
        _typingBadge.fontSize=14;
        _typingBadge.alignmentMode=kCAAlignmentCenter;
        _typingBadge.foregroundColor=NSColor.whiteColor.CGColor;
        _typingBadge.backgroundColor=[NSColor colorWithWhite:0.1 alpha:.9].CGColor;
        _typingBadge.cornerRadius=10;
        [self.layer addSublayer:_typingBadge];
    }
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    _typingBadge.frame=CGRectMake(floor((NSWidth(self.bounds)-360)/2),NSHeight(self.bounds)-52,360,27);
    _typingBadge.string=title;
    [CATransaction commit];
}
- (void)endTyping:(BOOL)done {
    if (!_typingPlan) return;
    [_typingTimer invalidate];
    _typingTimer=nil;
    [_typingPlan clear];
    _typingPlan=nil;
    NSString *title=done ? [NSString stringWithFormat:@"Отправлено символов · %lu",(unsigned long)_typed] :
        (_changedLayout ? @"Ввод остановлен. Проверьте раскладку" : @"Ввод остановлен");
    if (!done && _changedLayout && _layoutUncertain) _layoutUncertain();
    [self showBriefStatus:title];
}
- (void)showBriefStatus:(NSString *)message {
    if (_typingPlan) return;
    [_lastBadge removeFromSuperlayer];
    [self showTypingStatus:message];
    CATextLayer *badge=_typingBadge;
    _lastBadge=badge;
    _typingBadge=nil;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,1500*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        [badge removeFromSuperlayer];
    });
}
- (void)cancelTyping { [self endTyping:NO]; }
- (void)typingTick:(NSTimer *)timer {
    if (timer!=_typingTimer || !_typingPlan) return;
    if (![self active] || atomic_load(&stopping)) { [self cancelTyping]; return; }
    RNTypingStep step=[_typingPlan step:_stepIndex];
    if (![self sendChord:step.chord]) {
        // A refused key-up cannot tell us whether the OS already toggled.
        if (step.change) _changedLayout=YES;
        [self cancelTyping]; return;
    }
    if (step.change) _changedLayout=!_changedLayout;
    else _typed++;
    if (++_stepIndex==_typingPlan.count) { [self endTyping:YES]; return; }
    // No catch-up bursts after stalls. Give the host and VDI time to
    // acknowledge a layout change before sending any printable keys.
    NSTimeInterval delay=step.change ? .40 : step.chord.vk==13 ? .14 : _typingInterval;
    timer.fireDate=[NSDate dateWithTimeIntervalSinceNow:delay];
    if (step.change || _typed%4==0) [self showTypingStatus:[NSString stringWithFormat:
        @"Ввод с Mac   %lu / %lu     ·     Esc  Остановить",(unsigned long)_typed,(unsigned long)_typingPlan.characters]];
}
- (BOOL)startTyping:(RNTypingPlan *)plan rate:(NSInteger)rate {
    if (![self active] || _typingPlan || !plan.count || plan.problem || atomic_load(&stopping)) return NO;
    [self releaseAll];
    [_lastBadge removeFromSuperlayer];
    _typingPlan=plan;
    _typed=_stepIndex=0;
    _changedLayout=NO;
    _typingInterval=1./(rate==10 || rate==50 ? rate : 25);
    [self showTypingStatus:@"Ввод с Mac     ·     Esc  Остановить"];
    __weak Screen *owner=self;
    _typingTimer=[NSTimer scheduledTimerWithTimeInterval:_typingInterval repeats:YES block:^(NSTimer *timer){
        Screen *screen=owner;
        if (!screen) [timer invalidate];
        else [screen typingTick:timer];
    }];
    _typingTimer.fireDate=[NSDate dateWithTimeIntervalSinceNow:.18];
    return YES;
}
- (void)releaseAll {
    [self cancelTyping];
    _maybeLayout=NO;
    [self clearPointer];
    for (unsigned i=0;i<128;i++) if (_keys[i]) { sendKey(i,false,0); _keys[i]=NO; }
    for (unsigned i=1;i<=5;i++) if (_buttons[i]) {
        sendButton(i,NO); _buttons[i]=NO;
    }
    _dx=_dy=0;
}
- (BOOL)active {
    return _forwarding && self.window.isKeyWindow && self.window.firstResponder==self &&
           NSApp.active && !atomic_load(&stopping);
}
// Submit a complete chord in one AppKit turn. Always unwind in reverse
// order, including a partial enqueue failure. No delayed key events survive
// a disconnect. This layer only receives prevalidated physical keystrokes.
- (BOOL)sendChord:(RNChord)chord {
    if (![self active] || !chord.vk) return NO;
    for (unsigned i=1;i<=5;i++) if (_buttons[i]) return NO;
    for (unsigned i=0;i<128;i++) if (_keys[i]) return NO;
    const RNChord mods[]={{0xa2,MODIFIER_CTRL},{0xa4,MODIFIER_ALT},
                          {0xa0,MODIFIER_SHIFT},{0x5b,MODIFIER_META}};
    uint8_t held=0;
    BOOL ok=YES;
    for (int i=0;i<4;i++) {
        if (!(chord.modifiers&mods[i].modifiers)) continue;
        if (!sendVK(mods[i].vk,true,held|mods[i].modifiers)) { ok=NO; break; }
        held|=mods[i].modifiers;
    }
    if (ok) {
        ok=sendVK(chord.vk,true,held);
        if (ok) ok=releaseVK(chord.vk,held);
    }
    for (int i=3;i>=0;i--) {
        if (!(held&mods[i].modifiers)) continue;
        held&=~mods[i].modifiers;
        if (!releaseVK(mods[i].vk,held)) ok=NO;
    }
    return ok;
}
// Unlike the explicit layout command or a typing plan, customizable
// shortcuts do not establish the resulting language on the remote PC.
- (BOOL)sendShortcut:(RNChord)chord {
    BOOL sent=[self sendChord:chord];
    if (chord.vk==32 && (chord.modifiers==MODIFIER_META ||
        (_layoutShortcut==RNCtrlSpace && chord.modifiers==MODIFIER_CTRL)) && _layoutUncertain)
        _layoutUncertain();
    return sent;
}
- (BOOL)remoteCommand:(RNRemoteCommand)action {
    if (![self active]) return NO;
    if (action==RNLocalRelease) { [self releaseAll]; return YES; }
    return !_typingPlan && [self sendShortcut:RNSystemChord(action)];
}
- (BOOL)performKeyEquivalent:(NSEvent *)event {
    if (event.type==NSEventTypeKeyDown && [self active]) {
        if (_typingPlan) {
            if (event.isARepeat && event.keyCode==9 && (event.modifierFlags&NSEventModifierFlagCommand)) return YES;
            [self cancelTyping];
            if (event.keyCode==53) return YES;
        }
        NSEventModifierFlags flags=event.modifierFlags & (NSEventModifierFlagCommand|NSEventModifierFlagOption|
            NSEventModifierFlagControl|NSEventModifierFlagShift|NSEventModifierFlagFunction);
        // Bind the physical key on both US and Russian Mac keyboards. Keep
        // the existing Ctrl+C/V mapping when quick paste has not been enabled.
        if (flags==NSEventModifierFlagCommand && event.keyCode==9 && _requestQuickPaste) {
            if (!event.isARepeat) _requestQuickPaste();
            return YES;
        }
        if (flags==NSEventModifierFlagCommand && event.keyCode==37 && _requestLanguage) {
            if (!event.isARepeat) _requestLanguage();
            return YES;
        }
        if (flags==(NSEventModifierFlagCommand|NSEventModifierFlagShift) && event.keyCode==8 && _requestCopyText) {
            if (!event.isARepeat) _requestCopyText();
            return YES;
        }
        if (_requestTyping && event.keyCode==9 && flags==(NSEventModifierFlagCommand|NSEventModifierFlagShift)) {
            if (!event.isARepeat) _requestTyping();
            return YES;
        }
        if (flags==(NSEventModifierFlagOption|NSEventModifierFlagCommand) && event.keyCode<128 && vk[event.keyCode]) {
            // Match the physical key even when the Mac itself uses Cyrillic.
            for (NSArray *row in _shortcutRows) if ([row[0] intValue]==vk[event.keyCode]) {
                if (!event.isARepeat && ![self sendShortcut:RNRowChord(row)]) NSBeep();
                return YES;
            }
        }
        if (!_macShortcuts) return [super performKeyEquivalent:event];
        RNChord chord=RNMacChord(event.keyCode,event.modifierFlags);
        if (chord.vk) {
            if (!event.isARepeat && ![self sendChord:chord]) NSBeep();
            return YES;
        }
    }
    return [super performKeyEquivalent:event];
}
- (void)keyDown:(NSEvent *)e {
    _maybeLayout=NO;
    if (_typingPlan) { [self cancelTyping]; return; }
    unsigned k=e.keyCode;
    if (![self active] || e.isARepeat || (e.modifierFlags&NSEventModifierFlagCommand) ||
        k>=128 || !vk[k] || _keys[k]) return;
    _keys[k]=sendKey(k,true,modifiers(e.modifierFlags));
    if (_keys[k] && k==49 && _layoutShortcut==RNCtrlSpace &&
        modifiers(e.modifierFlags)==MODIFIER_CTRL && _layoutUncertain) _layoutUncertain();
}
- (void)keyUp:(NSEvent *)e {
    unsigned k=e.keyCode;
    if (k<128 && _keys[k] && sendKey(k,false,modifiers(e.modifierFlags))) _keys[k]=NO;
}
- (void)flagsChanged:(NSEvent *)e {
    // A quick paste starts on V-down while Command is still pressed.
    if (_typingPlan && (e.keyCode==54 || e.keyCode==55) && !(e.modifierFlags&NSEventModifierFlagCommand)) return;
    if (_typingPlan) { [self cancelTyping]; return; }
    if (![self active]) return;
    unsigned k=e.keyCode;
    NSEventModifierFlags f=e.modifierFlags,flag,devMask,pairMask;
    if (f&NSEventModifierFlagCommand) { [self releaseAll]; return; }
    switch(k) {
        case 56: flag=NSEventModifierFlagShift; devMask=NX_DEVICELSHIFTKEYMASK; pairMask=NX_DEVICELSHIFTKEYMASK|NX_DEVICERSHIFTKEYMASK; break;
        case 60: flag=NSEventModifierFlagShift; devMask=NX_DEVICERSHIFTKEYMASK; pairMask=NX_DEVICELSHIFTKEYMASK|NX_DEVICERSHIFTKEYMASK; break;
        case 58: flag=NSEventModifierFlagOption; devMask=NX_DEVICELALTKEYMASK; pairMask=NX_DEVICELALTKEYMASK|NX_DEVICERALTKEYMASK; break;
        case 61: flag=NSEventModifierFlagOption; devMask=NX_DEVICERALTKEYMASK; pairMask=NX_DEVICELALTKEYMASK|NX_DEVICERALTKEYMASK; break;
        case 59: flag=NSEventModifierFlagControl; devMask=NX_DEVICELCTLKEYMASK; pairMask=NX_DEVICELCTLKEYMASK|NX_DEVICERCTLKEYMASK; break;
        case 62: flag=NSEventModifierFlagControl; devMask=NX_DEVICERCTLKEYMASK; pairMask=NX_DEVICELCTLKEYMASK|NX_DEVICERCTLKEYMASK; break;
        case 57:
            // macOS can bind Caps Lock to input source selection. Mirroring
            // that event as a physical Caps Lock as well would invert case.
            if (!_followLanguage) { sendKey(k,true,0); sendKey(k,false,0); }
            return;
        default: return;
    }
    BOOL down=(f&pairMask) ? (f&devMask)!=0 : ((f&flag) && !_keys[k]);
    if (_keys[k]!=down && sendKey(k,down,modifiers(f))) {
        _keys[k]=down;
        BOOL layoutChord=(_layoutShortcut==RNAltShift && modifiers(f)==(MODIFIER_ALT|MODIFIER_SHIFT)) ||
            (_layoutShortcut==RNCtrlShift && modifiers(f)==(MODIFIER_CTRL|MODIFIER_SHIFT));
        if (!down && _maybeLayout && !layoutChord && _layoutUncertain) _layoutUncertain();
        _maybeLayout=down && layoutChord;
    }
}
// Keep every changed pixel. Avoid requeueing the same absolute point on
// every trackpad tick. Always anchor a new press, and refresh after 100 ms.
- (BOOL)transmitX:(int)x y:(int)y force:(BOOL)force motion:(BOOL)motion {
    CGSize size=self.videoSize;
    uint64_t t=nowUS();
    BOOL hover=motion && !_agentHasPointer && !_typingPlan && !_buttons[1] &&
        !_buttons[2] && !_buttons[3] && !_buttons[4] && !_buttons[5];
    if (!hover && _lastHover) @synchronized(self) {
        _lastHover=0;
        _arrow=(RNArrowHistory){0};
        RNResetTrail(&_trail);
    }
    if (!force && _sentAt && t-_sentAt<100000 && _lastSent.x==x && _lastSent.y==y) return YES;
    if (LiSendMousePositionEvent(x,y,(short)size.width,(short)size.height)!=0) {
        [self clearPointer];
        return NO;
    }
    _sentAt=t;
    _lastSent=(RNPoint){x,y};
    if (_localCursor || _measurePointer) {
        @synchronized(self) {
            BOOL changed=_trail.count && (_trail.points[0].x!=x || _trail.points[0].y!=y);
            RNRecordPoint(&_trail,x,y,size.width,size.height,t);
            if (hover) _lastHover=t;
            if (motion && _measurePointer && !_agentHasPointer) {
                _motion.lastMotion=t;
                if (changed && _trail.count>=2) {
                    _trail.measured[0]=t;
                    if (_motion.moves<UINT_MAX) _motion.moves++;
                }
            }
        }
    }
    return YES;
}
- (BOOL)position:(NSEvent *)e force:(BOOL)force motion:(BOOL)motion {
    if (_agentHasPointer || ![self active]) return NO;
    NSPoint p=[self convertPoint:e.locationInWindow fromView:nil];
    int x,y;
    CGSize size=self.videoSize;
    if (NSPointInRect(p,_cursorExclusion) || !RNMouseInFrame(p,RNFitRect(self.bounds,size),size,&x,&y)) {
        [self clearPointer];
        return NO;
    }
    return [self transmitX:x y:y force:force motion:motion];
}
- (BOOL)position:(NSEvent *)e { return [self position:e force:NO motion:YES]; }
- (BOOL)agentNeutral { return self.inputIdle; }
- (BOOL)inputIdle {
    if (_typingPlan) return NO;
    for (unsigned i=0;i<128;i++) if (_keys[i]) return NO;
    for (unsigned i=1;i<=5;i++) if (_buttons[i]) return NO;
    return YES;
}
- (BOOL)agentMoveX:(int)x y:(int)y {
    if (![self active] || _typingPlan || x<0 || y<0 ||
        x>=_videoSize.width || y>=_videoSize.height) return NO;
    BOOL sent=[self transmitX:x y:y force:YES motion:NO];
    if (sent && _buttons[BUTTON_LEFT] && _interactiveMotion) _interactiveMotion();
    return sent;
}
- (BOOL)agentButton:(int)button down:(BOOL)down {
    if (button!=BUTTON_LEFT && button!=BUTTON_MIDDLE && button!=BUTTON_RIGHT) return NO;
    if (_buttons[button]==down || (down && (![self active] || !self.agentNeutral))) return NO;
    if (!sendButton(button,down)) return NO;
    _buttons[button]=down;
    return YES;
}
- (BOOL)agentWheel:(int)steps {
    if (!steps || steps < -12 || steps>12 || ![self active] || !self.agentNeutral ||
        LiSendHighResScrollEvent((short)(steps*120))) return NO;
    if (_interactiveMotion) _interactiveMotion();
    return YES;
}
- (void)button:(NSEvent *)e down:(BOOL)down {
    static const int map[]={BUTTON_LEFT,BUTTON_RIGHT,BUTTON_MIDDLE,BUTTON_X1,BUTTON_X2};
    if (e.buttonNumber<0 || e.buttonNumber>=5) return;
    int b=map[e.buttonNumber];
    if (_agentHasPointer || (!down && !_buttons[b])) return;
    if (down) [self cancelTyping];
    if (down && _forwarding) [self.window makeFirstResponder:self];
    if (![self position:e force:down motion:NO] && down) return;
    if (_buttons[b]==down) return;
    if (sendButton(b,down)) _buttons[b]=down;
}
- (void)mouseDown:(NSEvent *)e { [self button:e down:YES]; }
- (void)rightMouseDown:(NSEvent *)e { [self button:e down:YES]; }
- (void)otherMouseDown:(NSEvent *)e { [self button:e down:YES]; }
- (void)mouseUp:(NSEvent *)e { [self button:e down:NO]; }
- (void)rightMouseUp:(NSEvent *)e { [self button:e down:NO]; }
- (void)otherMouseUp:(NSEvent *)e { [self button:e down:NO]; }
- (void)mouseMoved:(NSEvent *)e { [self position:e]; }
- (void)mouseDragged:(NSEvent *)e {
    if ([self position:e] && _interactiveMotion) _interactiveMotion();
}
- (void)rightMouseDragged:(NSEvent *)e { [self mouseDragged:e]; }
- (void)otherMouseDragged:(NSEvent *)e { [self mouseDragged:e]; }
- (void)setScrollPercent:(NSInteger)value {
    _scrollPercent=RNScrollPercent(value);
    _dx=_dy=0;
}
- (void)setInvertScroll:(BOOL)invert {
    _invertScroll=invert;
    _dx=_dy=0;
}
- (void)scrollWheel:(NSEvent *)e {
    if (_noMomentum && e.momentumPhase!=NSEventPhaseNone) return;
    [self cancelTyping];
    if (![self position:e force:NO motion:NO]) return;
    double scale=RNScrollScale(e.hasPreciseScrollingDeltas,_scrollPercent,_invertScroll);
    _dx+=scale*e.scrollingDeltaX; _dy+=scale*e.scrollingDeltaY;
    int x=(int)fmax(-32767,fmin(32767,_dx)),y=(int)fmax(-32767,fmin(32767,_dy));
    if (x) { LiSendHighResHScrollEvent(x); _dx-=x; }
    if (y) { LiSendHighResScrollEvent(y); _dy-=y; }
    if ((x || y) && _interactiveMotion) _interactiveMotion();
}
@end
