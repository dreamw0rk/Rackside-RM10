// SPDX-License-Identifier: GPL-3.0-or-later
// Deterministic AppKit-to-Moonlight boundary test. No transport is linked.
#import "Native.h"
#include <assert.h>
#include <stdio.h>
static uint64_t clockUS=1000000;
#define nowUS() clockUS
#import "Input.m"
#import "PointerReceipt.h"
#undef nowUS

atomic_bool stopping;
static int lastX,lastY,moves,buttons,wheel,updates,failButtonUp,failPress,keys;
int LiSendMousePositionEvent(short x,short y,short w,short h) {
    assert(x>=0 && y>=0 && x<w && y<h);
    moves++;lastX=x;lastY=y;
    return 0;
}
int LiSendKeyboardEvent(short code,char action,char flags) {
    (void)code;(void)flags;
    if (action==KEY_ACTION_DOWN && failPress) {failPress=0;return -1;}
    keys+=action==KEY_ACTION_DOWN?1:-1;
    assert(keys>=0);return 0;
}
int LiSendMouseButtonEvent(char action,int button) {
    assert(button==BUTTON_LEFT);
    if (action==BUTTON_ACTION_PRESS && failPress) {failPress=0; return -1;}
    if (action==BUTTON_ACTION_RELEASE && failButtonUp) {failButtonUp=0;return -1;}
    buttons+=action==BUTTON_ACTION_PRESS?1:-1;
    assert(buttons==0 || buttons==1);
    return 0;
}
int LiSendHighResHScrollEvent(short x) { (void)x;return 0; }
int LiSendHighResScrollEvent(short y) { wheel+=y;return 0; }
@interface MotionScreen : Screen
@end
@implementation MotionScreen
- (BOOL)active { return self.forwarding; }
- (NSPoint)convertPoint:(NSPoint)point fromView:(NSView *)view { (void)view;return point; }
@end
@interface MotionEvent : NSObject
@property NSPoint locationInWindow;
@property NSInteger buttonNumber;
@property NSEventPhase momentumPhase;
@property BOOL hasPreciseScrollingDeltas,isARepeat;
@property CGFloat scrollingDeltaX,scrollingDeltaY;
@property unsigned short keyCode;
@property NSEventModifierFlags modifierFlags;
@end
@implementation MotionEvent
@end

#ifndef PZ_MOTION_BASELINE
#include "PointerTime.inc"
#include "PointerDelivery.inc"
#endif
int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        MotionScreen *s=[[MotionScreen alloc] initWithFrame:NSMakeRect(0,0,1920,1080)];
        s.videoSize=CGSizeMake(1920,1080);
        s.forwarding=YES;
        s.scrollPercent=100;
        s.interactiveMotion=^{updates++;};
        MotionEvent *e=[MotionEvent new];
        e.locationInWindow=NSMakePoint(480,360);
        e.hasPreciseScrollingDeltas=YES;
        e.scrollingDeltaY=1;
        for (int i=0;i<240;i++) {
            clockUS+=4000;
            [s scrollWheel:(id)e];
        }
        assert(wheel==720 && lastX==480 && lastY==720);
        printf("240 stationary scroll samples: position=%d vertical_delta=%d activity=%d\n",moves,wheel,updates);
#ifndef PZ_MOTION_BASELINE
        assert(moves==10 && updates==240);
#endif
        int before=moves;
        for (int i=0;i<1000;i++) {
            e.locationInWindow=NSMakePoint(600+i/4,360);
            clockUS+=1000;
            [s mouseMoved:(id)e];
            assert(lastX==600+i/4 && lastY==720);
        }
        printf("1000 moves covering 250 distinct pixels: position=%d final=(%d,%d)\n",moves-before,lastX,lastY);
#ifndef PZ_MOTION_BASELINE
        assert(moves-before==250 && updates==240);
        before=moves;
        [s mouseDown:(id)e];
        assert(moves==before+1 && buttons==1);
        for (int i=0;i<100;i++) {
            clockUS+=2000;
            e.locationInWindow=NSMakePoint(501-i,180+i);
            [s mouseDragged:(id)e];
            assert(lastX==501-i && lastY==900-i);
        }
        assert(updates==340 && moves-before==101);
        failButtonUp=1;
        [s mouseUp:(id)e];
        assert(!failButtonUp && !buttons);
        failPress=1;
        [s mouseDown:(id)e];
        [s mouseUp:(id)e];
        assert(!buttons && !failPress);
        failPress=1;
        [s keyDown:(id)e];
        [s keyUp:(id)e];
        assert(!keys && !failPress);
        [s keyDown:(id)e]; assert(keys==1);
        [s releaseAll]; assert(!keys);
        before=moves;
        [s mouseMoved:(id)e];
        assert(moves==before+1);
        s.agentHasPointer=YES;
        [s mouseMoved:(id)e];
        [s mouseDown:(id)e];
        assert(moves==before+1 && !buttons);
        s.agentHasPointer=NO;
        s.forwarding=NO;
        [s scrollWheel:(id)e];
        assert(wheel==720 && updates==340);
        pointerTimingTest();
        checkVisualProof();
        puts("Forced click anchor, every changed drag point, takeover, view-only and refused keys/buttons OK");
#else
        (void)before;
#endif
    }
}
