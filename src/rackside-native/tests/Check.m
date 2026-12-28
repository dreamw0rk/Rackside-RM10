// SPDX-License-Identifier: GPL-3.0-or-later
// Linked only with a loopback fixture. No HID delivery or real pairing files.
#import "Native.h"
#include <IOKit/hidsystem/IOLLEvent.h>
#include <assert.h>

static int failVK, releaseOnce, keys[256], kcount, mouseCount, actions[8];
atomic_bool stopping;
int LiSendKeyboardEvent(short k,char a,char m) {
    if (releaseOnce==(k&255) && a==KEY_ACTION_UP) { releaseOnce=0; return -1; }
    if (failVK==(k&255) && a==KEY_ACTION_DOWN) return -1;
    assert(kcount<256);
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
static int horizontal,vertical;
int LiSendHighResHScrollEvent(short x) { horizontal+=x; return 0; }
int LiSendHighResScrollEvent(short y) { vertical+=y; return 0; }
@interface ScrollFixture : NSObject
@property BOOL hasPreciseScrollingDeltas;
@property NSEventPhase momentumPhase;
@property CGFloat scrollingDeltaX,scrollingDeltaY;
@end
@implementation ScrollFixture
- (NSPoint)locationInWindow { return NSMakePoint(480,300); }
@end
@interface Screen (CursorTest)
- (NSCursor *)videoCursor;
@end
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
    s.localCursor=YES;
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
    RNPoint pts[RNPointerCapacity];
    uint64_t epoch,old;
    assert([s pointerTargets:pts size:s.videoSize epoch:&old]==0); // held button
    NSCursor *remote=[s videoCursor];
    NSBitmapImageRep *blank=[NSBitmapImageRep imageRepWithData:remote.image.TIFFRepresentation];
    assert(blank && blank.hasAlpha);
    for (int row=0;row<blank.pixelsHigh;++row) for (int col=0;col<blank.pixelsWide;++col)
        assert([blank colorAtX:col y:row].alphaComponent==0);
    puts("Unknown HDMI pointer: no ring and no second arrow");
    for (RNPointerKind kind=RNArrow;kind<=RNContourArrow;kind++) {
        [s cursorProbe:(RNArrowLocation){10,10,12,19} kind:kind local:YES tracking:NO epoch:old arrival:nowUS()];
        assert([s videoCursor]==remote);
    }
    assert(![s respondsToSelector:NSSelectorFromString(@"pointerMatch:epoch:")]);
    s.forwarding=NO;
    assert([s pointerTargets:pts size:s.videoSize epoch:&epoch]==0 && epoch!=old);
    [s cursorProbe:(RNArrowLocation){30,20,12,19} kind:RNArrow local:YES tracking:NO epoch:old arrival:nowUS()];
    assert([s videoCursor]==remote);
    puts("No separate AppKit pointer on confirmed, unknown or stale frames OK");
    s.forwarding=YES;
    s.localCursor=NO;
    assert([s videoCursor]==remote);
    s.cursorExclusion=NSMakeRect(400,250,160,100);
    [s mouseMoved:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:NSMakePoint(480,300)
        modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 clickCount:0 pressure:0]];
    assert(mouseCount==1);
    s.cursorExclusion=NSZeroRect;
    [s mouseMoved:[NSEvent mouseEventWithType:NSEventTypeMouseMoved location:NSMakePoint(480,300)
        modifierFlags:0 timestamp:0 windowNumber:0 context:nil eventNumber:0 clickCount:0 pressure:0]];
    assert([s pointerTargets:pts size:s.videoSize epoch:&epoch]==0);
    s.forwarding=NO;
    assert(actions[1]==BUTTON_ACTION_RELEASE);
    assert(![s remoteCommand:RNRemoteDelete]);
    s.forwarding=YES;
    s.macShortcuts=YES;
    kcount=0;
    assert([s performKeyEquivalent:key(8,NSEventModifierFlagCommand)]);
    assert([s performKeyEquivalent:key(9,NSEventModifierFlagCommand)]);
    assert([s performKeyEquivalent:key(6,NSEventModifierFlagCommand|NSEventModifierFlagShift)]);
    int edit[]={0xa2,'C',-'C',-0xa2,0xa2,'V',-'V',-0xa2,0xa2,'Y',-'Y',-0xa2};
    assert(kcount==12 && !memcmp(keys,edit,sizeof edit));
    for (int k=0;k<128;k++) {
        RNChord c=RNMacChord(k,NSEventModifierFlagCommand);
        assert(!!c.vk==(k==0 || k==1 || k==3 || k==6 || k==7 || k==8 || k==9));
        assert(!RNMacChord(k,NSEventModifierFlagCommand|NSEventModifierFlagControl).vk);
        assert(!RNMacChord(k,NSEventModifierFlagCommand|NSEventModifierFlagOption).vk);
    }
    assert(![s performKeyEquivalent:key(12,NSEventModifierFlagCommand)] && kcount==12);
    kcount=0;
    releaseOnce=0x23;
    assert([s remoteCommand:RNRemoteEnd] && !releaseOnce);
    int end[]={0xa2,0xa4,0x23,-0x23,-0xa4,-0xa2};
    assert(kcount==6 && !memcmp(keys,end,sizeof end));
    kcount=0;
    failVK=0xa4;
    assert(![s remoteCommand:RNRemoteDelete]);
    assert(kcount==2 && keys[0]==0xa2 && keys[1]==-0xa2);
    failVK=0;
    for (int action=RNTaskSwitch;action<RNLocalRelease;action++) {
        kcount=0;
        assert([s remoteCommand:action]);
        assert(kcount>=2 && kcount%2==0);
        for (int i=0;i<kcount/2;i++) assert(keys[i]==-keys[kcount-1-i]);
    }
    kcount=0;
    [s keyDown:key(0,0)];
    assert(![s remoteCommand:RNRemoteDelete]);
    assert([s remoteCommand:RNLocalRelease]);
    assert(kcount==2 && keys[0]=='A' && keys[1]==-'A');
    s.forwarding=NO;
    assert(![s performKeyEquivalent:key(8,NSEventModifierFlagCommand)] && kcount==2);
    assert(RNScrollScale(YES,50,YES)==-1.5 && RNScrollScale(NO,200,NO)==240);
    assert(RNScrollScale(YES,0,NO)==3 && RNScrollScale(NO,-30,YES)==-120);
    ScrollFixture *scroll=[ScrollFixture new];
    scroll.scrollingDeltaX=1; scroll.scrollingDeltaY=-1;
    s.forwarding=YES; s.scrollPercent=150;
    [s scrollWheel:(id)scroll];
    assert(horizontal==180 && vertical==-180);
    s.invertScroll=YES; s.scrollPercent=50; s.noMomentum=YES;
    scroll.hasPreciseScrollingDeltas=YES; scroll.momentumPhase=NSEventPhaseChanged;
    int before=mouseCount;
    [s scrollWheel:(id)scroll];
    assert(mouseCount==before && horizontal==180 && vertical==-180);
    scroll.momentumPhase=NSEventPhaseNone;
    [s scrollWheel:(id)scroll]; [s scrollWheel:(id)scroll];
    assert(horizontal==177 && vertical==-177);
    s.forwarding=NO;
    [s scrollWheel:(id)scroll];
    assert(horizontal==177 && vertical==-177);
    s.forwarding=YES;
    kcount=0;
    [s flagsChanged:key(56,NSEventModifierFlagShift|NX_DEVICELSHIFTKEYMASK)];
    [s flagsChanged:key(60,NSEventModifierFlagShift|NX_DEVICELSHIFTKEYMASK|NX_DEVICERSHIFTKEYMASK)];
    [s flagsChanged:key(56,NSEventModifierFlagShift|NX_DEVICERSHIFTKEYMASK)];
    [s flagsChanged:key(60,0)];
    int shifts[]={0xa0,0xa1,-0xa0,-0xa1};
    assert(kcount==4 && !memcmp(keys,shifts,sizeof shifts));
    s.forwarding=NO;
    puts("VDI chords, rollback, view-only, Mac shortcuts and scroll tuning OK");
    puts("Input mapping, Command, mute, focus release and centre OK");
}
#include "Typing.inc"
int main(int argc,const char **argv) {
    @autoreleasepool {
        assert(argc==3);
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        testInput();
        if (!strcmp(argv[2],"free")) testTyping();
        NSString *ip=@"127.0.0.1", *dir=@(argv[1]), *mode=@(argv[2]);
        [NSUserDefaults.standardUserDefaults registerDefaults:@{@"PairedProfiles":@{ip:dir}}];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            @autoreleasepool {
                Control *c=[[Control alloc] initWithHost:ip];
                assert(c.paired);
                Control *isolated=[[Control alloc] initWithHost:ip identityDirectory:[dir stringByAppendingPathComponent:@"separate"]];
                assert(isolated && !isolated.paired);
                if ([mode isEqual:@"inband"]) {
                    NSInteger code=0;
                    NSDictionary *probe=[c rateWithNonce:0 kbps:0 level:0 rtt:4 jitter:1 gaps:0 frames:60 httpStatus:&code];
                    assert(code==200 && [probe[@"gen"] isEqual:@"18446744073709551615"] && [probe[@"current"] intValue]==60000);
                    NSDictionary *set=[c rateWithNonce:UINT64_MAX kbps:25000 level:1 rtt:12 jitter:3 gaps:1 frames:59 httpStatus:&code];
                    assert(code==200 && [set[@"current"] intValue]==25000 && [set[@"level"] intValue]==1 && [set[@"pacing_kbps"] intValue]==33750);
                    NSString *err=nil;
                    NSDictionary *st=[c boardRequest:@"status" httpStatus:&code errorText:&err];
                    assert(code==200 && [st[@"ready"] isEqual:@"dvbm"] && [st[@"signal"] isEqual:@"2304x1440"]);
                    exit(0);
                }
                BOOL retry=[mode hasPrefix:@"retry"];
                BOOL timeout=[mode isEqual:@"timeout"];
                BOOL cancelRead=[mode isEqual:@"cancel-read"];
                BOOL cancelLaunch=[mode isEqual:@"cancel-launch"];
                __block int retries=0,launches=0;
                if (retry || timeout || cancelRead || cancelLaunch || [mode isEqual:@"no-relaunch"] || [mode isEqual:@"badpin"]) {
                    __weak Control *weak=c;
                    c.startupMessage=^(NSString *message,BOOL canCancel){
                        if ([message hasPrefix:@"Повтор"]) ++retries;
                        if (!canCancel) { ++launches; if (cancelLaunch) [weak cancelStartup]; }
                        assert(![message containsString:ip] && ![message containsString:@"uniqueid"]);
                    };
                }
                if (cancelRead) {
                    double before=NSDate.timeIntervalSinceReferenceDate;
                    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,300*NSEC_PER_MSEC),
                        dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{ [c cancelStartup]; [c cancelStartup]; });
                    assert(![c check] && c.paired && !c.transientFailure && !retries && !launches);
                    assert(NSDate.timeIntervalSinceReferenceDate-before<2);
                    assert([c.problem containsString:@"отменено"]);
                    [c close];
                    exit(0);
                }
                c.wantsAudio=[mode isEqual:@"audio"];
                c.wantsDetail422=[mode isEqual:@"fhd120"];
                BOOL highRate=[mode hasSuffix:@"120"];
                NSString *resolution=[mode isEqual:@"auto120"] ? @"auto" :
                    [mode isEqual:@"fhd120"] ? @"1920x1080" : @"2304x1440";
                NSDictionary *p=highRate ? [c launchMode:resolution mbps:150 fps:120] :
                    [c launchMode:resolution mbps:60];
                if ([mode isEqual:@"free"] && !p) fprintf(stderr,"fixture error %s\n",c.problem.UTF8String);
                assert(retries==(retry || timeout));
                assert(launches==(retry || cancelLaunch || [mode isEqual:@"no-relaunch"]));
                if (timeout) {
                    fprintf(stderr,"Expected diagnostic %s\n",c.problem.UTF8String);
                    assert(c.transientFailure && [c.problem containsString:@"тайм-аут"] && [c.problem containsString:@"ответ устройства"]);
                }
                if ([mode isEqual:@"free"] || c.wantsAudio || highRate || retry) {
                    BOOL fhd=highRate && ![mode isEqual:@"wide120"];
                    assert(p && [p[@"audio"] boolValue]==c.wantsAudio && [p[@"url"] hasPrefix:@"rtsp"] && [p[@"key"] length]==24);
                    assert([p[@"width"] intValue]==(fhd ? 1920 : 2304) && [p[@"height"] intValue]==(fhd ? 1080 : 1440));
                    assert([p[@"fps"] intValue]==(fhd ? 120 : 60) && [p[@"mbps"] intValue]==(highRate ? 150 : 60));
                } else {
                    assert(!p);
                    if ([mode isEqual:@"badpin"]) assert([c.problem containsString:@"Сертификат RM10 изменился"]);
                }
                [c close];
                [c close];
                exit(0);
            }
        });
        [NSApp run];
    }
    return 1;
}
