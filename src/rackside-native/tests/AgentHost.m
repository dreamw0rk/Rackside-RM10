// SPDX-License-Identifier: GPL-3.0-or-later
// Test host: no pairing, network transport, remote HID or Mac screen APIs.
#if !PZ_AGENT_FIXTURE
#error This program must never be linked into a shipping application.
#endif
#import "agent/Session.h"
#import "agent/Input.h"
#include <assert.h>
#include <signal.h>
#import <CoreText/CoreText.h>
#import "agent/Scene.h"
atomic_bool stopping;
static NSMutableArray *events;
static BOOL foreground=YES;
static BOOL failDown=NO,failUp=NO;
static BOOL failPoint=NO;
int LiSendKeyboardEvent(short k,char a,char m) {
    int key=k&255;
    if (a==KEY_ACTION_DOWN && failDown && key<128) {failDown=NO;return -1;}
    [events addObject:@[@"key",@(a==KEY_ACTION_DOWN?key:-key),@(m)]];
    return 0;
}
int LiSendMousePositionEvent(short x,short y,short w,short h) {
    if (failPoint) {failPoint=NO;return -1;}
    [events addObject:@[@"move",@(x),@(y),@(w),@(h)]];
    return 0;
}
int LiSendMouseButtonEvent(char action,int button) {
    if (action==BUTTON_ACTION_RELEASE && failUp) {failUp=NO;return -1;}
    [events addObject:@[@"button",@(action==BUTTON_ACTION_PRESS?button:-button)]];
    return 0;
}
int LiSendHighResHScrollEvent(short x) { [events addObject:@[@"hscroll",@(x)]];return 0; }
int LiSendHighResScrollEvent(short y) { [events addObject:@[@"scroll",@(y)]];return 0; }

@interface AgentMockScreen : Screen
@end
@implementation AgentMockScreen
- (BOOL)active { return foreground && self.forwarding && !atomic_load(&stopping); }
- (NSPoint)convertPoint:(NSPoint)p fromView:(NSView *)v { (void)v;return p; }
@end
// Simulated HDMI UI. The fixture draws into owned video memory only.
static void labels(CVPixelBufferRef frame) {
    size_t stride=CVPixelBufferGetBytesPerRowOfPlane(frame,0);
    uint8_t *base=CVPixelBufferGetBaseAddressOfPlane(frame,0);
    memset(base,235,1080*stride);
    memset(CVPixelBufferGetBaseAddressOfPlane(frame,1),128,540*CVPixelBufferGetBytesPerRowOfPlane(frame,1));
    CGColorSpaceRef space=CGColorSpaceCreateDeviceGray();
    CGContextRef ctx=CGBitmapContextCreate(base,1920,1080,8,stride,space,(CGBitmapInfo)kCGImageAlphaNone);
    CGColorSpaceRelease(space);
    assert(ctx);
    CTFontRef font=CTFontCreateWithName(CFSTR("Helvetica-Bold"),44,NULL);
    NSDictionary *style=@{(__bridge NSString *)kCTFontAttributeName:(__bridge id)font,
        (__bridge NSString *)kCTForegroundColorFromContextAttributeName:@YES};
    void (^draw)(NSString *,int,int)=^(NSString *text,int x,int y) {
        NSAttributedString *content=[[NSAttributedString alloc] initWithString:text attributes:style];
        CTLineRef line=CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)content);
        CGContextSetGrayFillColor(ctx,.08,1);
        CGContextSetTextPosition(ctx,x,1080-y);
        CTLineDraw(line,ctx);
        CFRelease(line);
    };
    draw(@"Open report",140,175);
    draw(@"Сохранить",1300,860);
    draw(@"Settings",145,490);
    draw(@"Settings",1200,360);
    draw(@"Reopen",300,970);
    for (int i=0;i<13;i++) draw(@"Archive",720,95+73*i);
    CFRelease(font);
    CGContextRelease(ctx);
}
@interface AgentMockVideo : NSObject
@property BOOL fresh,slow;
@property int scene,frames;
- (BOOL)hasRecentPresentation;
- (void)requestAgentFrame:(void (^)(CVPixelBufferRef))handler;
@end
@implementation AgentMockVideo
- (BOOL)hasRecentPresentation {return self.fresh;}
- (void)requestAgentFrame:(void (^)(CVPixelBufferRef))handler {
    if (!handler) return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(self.slow?450:5)*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        CVPixelBufferRef frame=NULL;
        int err=CVPixelBufferCreate(NULL,1920,1080,kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
            (__bridge CFDictionaryRef)@{(id)kCVPixelBufferIOSurfacePropertiesKey:@{}},&frame);
        assert(!err && frame);
        CVBufferSetAttachment(frame,kCVImageBufferYCbCrMatrixKey,kCVImageBufferYCbCrMatrix_ITU_R_709_2,
                              kCVAttachmentMode_ShouldPropagate);
        CVPixelBufferLockBaseAddress(frame,0);
        const int yuv[4][3]={{63,102,240},{173,42,26},{32,240,118},{235,128,128}};
        for (int j=0;j<1080;j++) {
            uint8_t *row=(uint8_t *)CVPixelBufferGetBaseAddressOfPlane(frame,0)+j*CVPixelBufferGetBytesPerRowOfPlane(frame,0);
            uint8_t *uv=(uint8_t *)CVPixelBufferGetBaseAddressOfPlane(frame,1)+(j/2)*CVPixelBufferGetBytesPerRowOfPlane(frame,1);
            for (int i=0;i<1920;i++) {
                int k=(j>=540?2:0)+(i>=960);
                row[i]=self.scene==1 || (self.scene==2 && i>=64 && i<160 && j>=64 && j<160) ? 136 : yuv[k][0];
                uv[i]=yuv[k][1+(i%2)];
            }
        }
        if (self.scene==3) labels(frame);
        self.frames++;
        CVPixelBufferUnlockBaseAddress(frame,0);
        handler(frame);
        CVPixelBufferRelease(frame);
    });
}
@end

static AgentMockScreen *screen;
static AgentMockVideo *video;
static PZAgentSession *agent;
static void (^decision)(BOOL);
static void answer(NSDictionary *data) {
    NSData *raw=[NSJSONSerialization dataWithJSONObject:data options:0 error:NULL];
    fwrite(raw.bytes,1,raw.length,stdout); fputc('\n',stdout); fflush(stdout);
}
static BOOL arm(void) {
    [agent stop];decision=nil;foreground=YES;atomic_store(&stopping,false);
    screen.forwarding=YES;screen.videoSize=CGSizeMake(1920,1080);
    video.fresh=YES;video.slow=NO;video.scene=0;
    agent=[[PZAgentSession alloc] initWithScreen:screen video:(Video *)video];
    agent.foreground=^BOOL{return foreground;};
    agent.ask=^(NSString *code,BOOL control,void (^decide)(BOOL)){
        assert(code.length==6);
        (void)control; decision=[decide copy];
    };
    agent.changed=^{screen.agentHasPointer=agent.state==PZAgentControl;};
    return [agent arm];
}
static void command(NSString *cmd) {
    if ([cmd isEqual:@"arm"]) assert(arm());
    if ([cmd isEqual:@"second"]) {
        PZAgentSession *extra=[[PZAgentSession alloc] initWithScreen:screen video:(Video *)video];
        extra.ask=agent.ask;extra.foreground=agent.foreground;
        assert(![extra arm]);
    }
    if ([cmd isEqual:@"stop"]) [agent stop];
    if ([cmd isEqual:@"yes"] || [cmd isEqual:@"no"]) {
        assert(decision);decision([cmd isEqual:@"yes"]);decision=nil;
    }
    if ([cmd isEqual:@"blur"]) {foreground=NO;[agent pause];}
    if ([cmd isEqual:@"focus"]) foreground=YES;
    if ([cmd isEqual:@"deny_input"]) screen.forwarding=NO;
    if ([cmd isEqual:@"resize"]) screen.videoSize=CGSizeMake(2304,1440);
    if ([cmd isEqual:@"stale"]) video.fresh=NO;
    if ([cmd isEqual:@"fresh"]) video.fresh=YES;
    if ([cmd isEqual:@"global_change"]) video.scene=1;
    if ([cmd isEqual:@"local_change"]) video.scene=2;
    if ([cmd isEqual:@"reset_change"]) video.scene=0;
    if ([cmd isEqual:@"labels"]) video.scene=3;
    if ([cmd isEqual:@"slow"]) video.slow=YES;
    if ([cmd isEqual:@"busy"]) atomic_store(&stopping,true);
    if ([cmd isEqual:@"fail_key"]) failDown=YES;
    if ([cmd isEqual:@"fail_up"]) failUp=YES;
    if ([cmd isEqual:@"fail_point"]) failPoint=YES;
    if ([cmd isEqual:@"expire"]) [agent setValue:@0 forKey:@"expires"];
    if ([cmd isEqual:@"old_frame"]) [agent setValue:@0 forKey:@"frameTime"];
    if ([cmd isEqual:@"quit"]) { [agent stop]; exit(0); }
    answer(@{@"state":@(agent.state),@"code":agent.code,@"events":[events copy],@"neutral":@(screen.agentNeutral),
             @"frames":@(video.frames),@"cached":@((BOOL)([agent valueForKey:@"approvedJPEG"]!=nil))});
    [events removeAllObjects];
}
int main(void) {
    @autoreleasepool {
        [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        CGSize size=CGSizeMake(1920,1080);
        assert(!PZTextBox(CGRectZero,size));
        assert(!PZTextBox(CGRectMake(2,1,.5,.5),size));
        assert(!PZTextBox(CGRectMake(NAN,.5,.5,.5),size));
        NSDictionary *corner=PZTextBox(CGRectMake(.9999,-.5,.2,.5001),size);
        assert([corner[@"x"] intValue]==1919 && [corner[@"y"] intValue]==1079);
        NSDictionary *full=PZTextBox(CGRectMake(0,0,1,1),size);
        assert([full[@"width"] intValue]==1920 && [full[@"height"] intValue]==1080);
        events=[NSMutableArray new];
        screen=[[AgentMockScreen alloc] initWithFrame:NSMakeRect(0,0,960,540)];
        video=[AgentMockVideo new];
        answer(@{@"ready":@YES});
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
            char buffer[128];
            while (fgets(buffer,sizeof(buffer),stdin)) @autoreleasepool {
                NSString *cmd=[@(buffer) stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
                dispatch_sync(dispatch_get_main_queue(),^{command(cmd);});
            }
            dispatch_async(dispatch_get_main_queue(),^{ [agent stop];exit(0); });
        });
        [NSApp run];
    }
    return 0;
}
