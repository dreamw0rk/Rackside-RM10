// SPDX-License-Identifier: GPL-3.0-or-later
// Linked only with a loopback fixture. No HID delivery or real pairing files.
#import "Native.h"
#include <assert.h>

static int keys[12], kcount, mouseCount, actions[8];
atomic_bool stopping;
int LiSendKeyboardEvent(short k,char a,char m) {
    assert(kcount<12);
    keys[kcount++]=(k&255)*(a==KEY_ACTION_DOWN?1:-1);
    return 0;
}
int LiSendMousePositionEvent(short x,short y,short w,short h) {
    assert(x==1152 && y==720 && w==2304 && h==1440);
    mouseCount++; return 0;
}
int LiSendMouseButtonEvent(char action,int button) {
    assert(button==BUTTON_LEFT && mouseCount<8); actions[mouseCount]=action; return 0;
}
int LiSendHighResHScrollEvent(short x) { return 0; }
int LiSendHighResScrollEvent(short y) { return 0; }
@interface TestScreen : Screen
@end
@implementation TestScreen
- (BOOL)active { return self.forwarding; }
- (NSPoint)convertPoint:(NSPoint)point fromView:(NSView *)from { return point; }
@end
static NSEvent *key(unsigned k,NSEventModifierFlags flags) {
    return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags
      timestamp:0 windowNumber:0 context:nil characters:@"" charactersIgnoringModifiers:@"" isARepeat:NO keyCode:k];
}
static void testInput(void) {
    TestScreen *s=[[TestScreen alloc] initWithFrame:NSMakeRect(0,0,960,600)];
    s.videoSize=RNSize(@"auto");
    [s keyDown:key(0,0)];
    assert(kcount==0);
    s.forwarding=YES;
    [s flagsChanged:key(56,NSEventModifierFlagShift)];
    [s keyDown:key(0,NSEventModifierFlagShift)];
    [s keyDown:key(0,NSEventModifierFlagShift)];
    [s releaseAll];
    [s keyDown:key(12,NSEventModifierFlagCommand)];
    assert(kcount==4 && keys[0]==0xa0 && keys[1]=='A' && keys[2]==-'A' && keys[3]==-0xa0);
    [s mouseDown:[NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(480,300)
        modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 clickCount:1 pressure:1]];
    assert(mouseCount==1 && actions[1]==BUTTON_ACTION_PRESS);
    s.forwarding=NO;
    assert(actions[1]==BUTTON_ACTION_RELEASE);
    puts("Input mapping, Command, mute, focus release and centre OK");
}
int main(int argc,const char **argv) {
    @autoreleasepool {
        assert(argc==3);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        testInput();
        NSString *ip=@"127.0.0.1", *dir=@(argv[1]), *mode=@(argv[2]);
        [NSUserDefaults.standardUserDefaults registerDefaults:@{@"PairedProfiles":@{ip:dir}}];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            @autoreleasepool {
                Control *c=[[Control alloc] initWithHost:ip];
                assert(c.paired);
                NSDictionary *p=[c launchMode:@"2304x1440" mbps:60];
                if ([mode isEqual:@"free"] && !p) fprintf(stderr,"fixture error %s\n",c.problem.UTF8String);
                if ([mode isEqual:@"free"]) assert(p && [p[@"url"] hasPrefix:@"rtsp"] && [p[@"key"] length]==24);
                else assert(!p);
                [c close];
                [c close];
                exit(0);
            }
        });
        [NSApp run];
    }
    return 1;
}
