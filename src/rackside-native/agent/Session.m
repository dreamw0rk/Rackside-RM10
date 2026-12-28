// SPDX-License-Identifier: GPL-3.0-or-later
#import "Session.h"
#import "Channel.h"
#import "Input.h"
#import "Scene.h"
#import "Labels.inc"
#import <CoreImage/CoreImage.h>
#import <ImageIO/ImageIO.h>
#include <signal.h>

enum { PZWaitSeconds=90, PZGrantSeconds=300, PZFrameSeconds=30 };

static NSDictionary *reject(NSString *state) {
    return @{@"ok":@NO,@"state":state};
}
static RNChord chord(NSDictionary *args) {
    NSString *key=args[@"key"];
    NSDictionary *named=@{@"Enter":@13,@"Escape":@27,@"Tab":@9,@"Space":@32,@"Backspace":@8,@"Delete":@46,
        @"Insert":@45,@"Home":@36,@"End":@35,@"PageUp":@33,@"PageDown":@34,@"Left":@37,@"Right":@39,@"Up":@38,@"Down":@40};
    unsigned vk=[named[key] unsignedIntValue];
    if (key.length==1) vk=[key characterAtIndex:0];
    else if ([key hasPrefix:@"F"]) vk=0x6f+[[key substringFromIndex:1] intValue];
    NSArray *mods=args[@"modifiers"];
    return (RNChord){vk,([mods containsObject:@"ctrl"]?MODIFIER_CTRL:0) |
        ([mods containsObject:@"alt"]?MODIFIER_ALT:0) | ([mods containsObject:@"shift"]?MODIFIER_SHIFT:0)};
}

// Encode one decoded HDMI surface, never a WindowServer image or overlay.
// Explicit sRGB context and in-memory destination, no EXIF or temp file.
static NSData *jpeg(CVPixelBufferRef image) {
    CIContext *ctx=[CIContext contextWithOptions:@{kCIContextCacheIntermediates:@NO}];
    CIImage *ci=[CIImage imageWithCVPixelBuffer:image];
    CGColorSpaceRef srgb=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    NSData *data=[ctx JPEGRepresentationOfImage:ci colorSpace:srgb
        options:@{(__bridge NSString *)kCGImageDestinationLossyCompressionQuality:@.88}];
    CGColorSpaceRelease(srgb);
    if (!data.length || data.length>5*1024*1024) return nil;
    return data;
}

@interface PZOperation : NSObject
@property(nonatomic,copy) PZReply reply;
@property(nonatomic,copy) PZConnected connected;
@property(nonatomic,copy) NSString *name;
@property(nonatomic,copy) NSDictionary *args;
@property(nonatomic,strong) RNTypingPlan *plan;
@property(nonatomic,strong) VNRecognizeTextRequest *recognition;
@property(nonatomic) NSUInteger step;
@property(nonatomic) uint64_t deadline;
@property(nonatomic) int button;
@property(nonatomic) BOOL held;
@end
@implementation PZOperation
@end

@implementation PZAgentSession {
    __weak Screen *_screen;
    __weak Video *_video;
    PZChannel *_channel;
    NSTimer *_timer;
    NSString *_client,*_frame;
    NSData *_samples,*_approvedJPEG;
    pid_t _pid;
    uint64_t _expires,_frameTime;
    CGSize _size;
    PZOperation *_op;
}
- (instancetype)initWithScreen:(Screen *)screen video:(Video *)video {
    if ((self=[super init])) { _screen=screen; _video=video; }
    return self;
}
- (BOOL)granted { return _state==PZAgentView || _state==PZAgentControl; }
- (unsigned)secondsLeft {
    uint64_t now=nowUS();
    return now>=_expires ? 0 : (unsigned)((_expires-now+999999)/1000000);
}
- (BOOL)paused {
    return self.granted && (!_foreground || !_foreground() || ![_video hasRecentPresentation] ||
        (_state==PZAgentControl && ![_screen active]));
}
- (NSString *)code { return _client ? [_client substringToIndex:6] : @""; }
- (void)notify { if (_changed) _changed(); }
- (void)end:(PZOperation *)op result:(NSDictionary *)result {
    if (!op || op!=_op) return;
    if (op.held) {
        if (![_screen agentButton:op.button down:NO]) {
            [_screen releaseAll];
            result=reject(@"release_failed");
        }
        op.held=NO;
    }
    [_video requestAgentFrame:nil];
    VNRecognizeTextRequest *request=op.recognition;
    op.recognition=nil;
    if (request) dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{ [request cancel]; });
    [op.plan clear];
    op.args=nil;
    _op=nil;
    op.reply(result);
}
- (void)pause {
    _frame=nil; _samples=nil; _approvedJPEG=nil;
    [self end:_op result:reject(@"paused")];
}
- (void)stop {
    if (_state==PZAgentOff) return;
    BOOL control=_state==PZAgentControl;
    _state=PZAgentOff;
    [_timer invalidate]; _timer=nil;
    [self pause];
    if (control) [_screen releaseAll];
    _pid=0; _client=nil; _expires=0;
    [_channel stop]; _channel=nil;
    [self notify];
}
- (void)tick {
    if (_state==PZAgentOff) return;
    if (!self.secondsLeft || !_video || !_screen || atomic_load(&stopping) ||
        (_pid && kill(_pid,0)<0) || !CGSizeEqualToSize(_size,_screen.videoSize) ||
        (_state==PZAgentControl && !_screen.forwarding)) {
        [self stop];return;
    }
    if (self.paused || (_frame && nowUS()-_frameTime>PZFrameSeconds*1000000ULL)) [self pause];
    if (_op && (!_op.connected() || nowUS()>=_op.deadline)) [self end:_op result:reject(@"interrupted")];
    [self notify];
}
- (BOOL)arm {
    NSAssert(NSThread.isMainThread,@"Session ownership is main-thread only");
    if (_state!=PZAgentOff || !_video || !_screen || !_ask || !_foreground ||
        atomic_load(&stopping) || _screen.typing) return NO;
    _size=_screen.videoSize;
    if (!RNKnownSize((int)_size.width,(int)_size.height)) return NO;
    __weak PZAgentSession *weak=self;
    _channel=[[PZChannel alloc] initWithHandler:^(pid_t pid,NSString *client,NSString *name,
            NSDictionary *args,PZConnected connected,PZReply reply){
        PZAgentSession *s=weak;
        if (s) [s call:pid client:client name:name args:args connected:connected reply:reply];
        else reply(reject(@"off"));
    }];
    if (!_channel) return NO;
    _state=PZAgentWaiting;
    _expires=nowUS()+PZWaitSeconds*1000000ULL;
    _timer=[NSTimer timerWithTimeInterval:.25 repeats:YES block:^(NSTimer *timer){
        PZAgentSession *s=weak;
        if (s) [s tick]; else [timer invalidate];
    }];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
    [self notify];
    return YES;
}
- (NSDictionary *)status {
    NSString *state=@[@"off",@"waiting",@"pending",@"view",@"control"][_state];
    return @{@"ok":@YES,@"state":self.paused?@"paused":state,@"permission":state,
        @"code":self.code,@"remaining_seconds":@(self.secondsLeft),@"busy":@((BOOL)(_op!=nil))};
}
- (BOOL)valid:(PZOperation *)op {
    if (op!=_op) return NO;
    if (!self.granted || !self.secondsLeft || !op.connected() || nowUS()>=op.deadline ||
        atomic_load(&stopping) || self.paused || !_video || !_screen ||
        !CGSizeEqualToSize(_size,_screen.videoSize)) {
        [self pause];return NO;
    }
    return YES;
}
- (void)inspect:(PZOperation *)op capture:(BOOL)capture {
    NSData *prior=_samples;
    _samples=nil;
    __weak PZAgentSession *weak=self;
    op.deadline=nowUS()+2000000;
    [_video requestAgentFrame:^(CVPixelBufferRef image){
        PZAgentSession *s=weak;
        if (!s || ![s valid:op]) return;
        if (!image || CVPixelBufferGetWidth(image)!=s->_size.width || CVPixelBufferGetHeight(image)!=s->_size.height) {
            [s end:op result:reject(@"source_changed")]; [s stop]; return;
        }
        uint64_t time=nowUS();
        CVPixelBufferRetain(image);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            NSData *current=PZSampleLuma(image);
            NSData *encoded=capture && current ? jpeg(image) : nil;
            NSString *data=[encoded base64EncodedStringWithOptions:0];
            CVPixelBufferRelease(image);
            dispatch_async(dispatch_get_main_queue(),^{
                PZAgentSession *live=weak;
                if (!live || ![live valid:op]) return;
                if (!current || (capture && !data) || nowUS()-time>1000000) {
                    [live end:op result:reject(@"frame_unavailable")];return;
                }
                if (!capture) {
                    if (nowUS()-live->_frameTime>PZFrameSeconds*1000000ULL ||
                        !PZSimilarScene(prior,current,live->_size,op.args)) {
                        [live end:op result:reject(@"scene_changed_capture_again")];return;
                    }
                    op.deadline=nowUS()+11000000;
                    [live step:op];
                    return;
                }
                live->_samples=current;
                live->_approvedJPEG=encoded;
                live->_frame=NSUUID.UUID.UUIDString;
                live->_frameTime=time;
                [live end:op result:@{@"ok":@YES,@"state":@"frame",@"frame_id":live->_frame,
                    @"width":@(live->_size.width),@"height":@(live->_size.height),@"expires_in_seconds":@(PZFrameSeconds),
                    @"origin":@"top_left",@"jpeg":data}];
            });
        });
    }];
}
- (void)findText:(PZOperation *)op {
    __weak PZAgentSession *weak=self;
    NSString *frame=_frame,*query=op.args[@"query"];
    CGSize size=_size;
    op.deadline=nowUS()+8000000;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            VNRecognizeTextRequest *request=[VNRecognizeTextRequest new];
            __block NSData *image=nil;
            dispatch_sync(dispatch_get_main_queue(),^{
                PZAgentSession *s=weak;
                if (![s valid:op]) return;
                if (![frame isEqual:s->_frame] || nowUS()-s->_frameTime>PZFrameSeconds*1000000ULL) {
                    [s pause];return;
                }
                op.recognition=request;
                image=s->_approvedJPEG;
            });
            NSDictionary *result=image ? PZFindLabels(image,size,query,request) : nil;
            image=nil;
            dispatch_async(dispatch_get_main_queue(),^{
                PZAgentSession *s=weak;
                op.recognition=nil;
                if (![s valid:op]) return;
                if (![frame isEqual:s->_frame] || nowUS()-s->_frameTime>PZFrameSeconds*1000000ULL) {
                    [s pause];return;
                }
                if (!result) { [s end:op result:reject(@"recognition_unavailable")];return; }
                NSMutableDictionary *locations=[result mutableCopy];
                locations[@"frame_id"]=frame;
                [s end:op result:locations];
            });
        }
    });
}
- (void)step:(PZOperation *)op {
    if (![self valid:op]) return;
    BOOL ok=YES,done=NO;
    int nextMS=35;
    NSDictionary *a=op.args;
    if (op.plan) {
        ok=[_screen sendChord:[op.plan step:op.step].chord];
        done=++op.step==op.plan.count;
        nextMS=40;
    } else if ([op.name isEqual:@"prizma_key"]) {
        ok=[_screen sendChord:chord(a)];
        done=YES;
    } else {
        int x=[a[@"x"] intValue],y=[a[@"y"] intValue];
        if (!op.step) ok=[_screen agentMoveX:x y:y];
        if (ok && [op.name isEqual:@"prizma_click"]) {
            BOOL press=!op.held;
            ok=[_screen agentButton:op.button down:press];
            if (ok) op.held=press;
            done=++op.step==2*[a[@"count"] unsignedIntValue];
            nextMS=press?35:65;
        } else if (ok && [op.name isEqual:@"prizma_drag"]) {
            if (!op.step) {
                ok=[_screen agentButton:BUTTON_LEFT down:YES];
                op.held=ok;
            } else if (op.step<=24) {
                int dx=[a[@"to_x"] intValue]-x,dy=[a[@"to_y"] intValue]-y;
                ok=[_screen agentMoveX:x+dx*(int)op.step/24 y:y+dy*(int)op.step/24];
            } else {
                // end:result: releases the button on every path.
                done=YES;
            }
            op.step++;
            nextMS=12;
        } else {
            if (ok && [op.name isEqual:@"prizma_scroll"]) ok=[_screen agentWheel:[a[@"steps"] intValue]];
            done=YES;
        }
    }
    if (!ok) { [self end:op result:reject(@"input_rejected")];[self stop];return; }
    if (done) { [self end:op result:@{@"ok":@YES,@"state":@"queued",@"capture_again":@YES}];return; }
    __weak PZAgentSession *weak=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)nextMS*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        [weak step:op];
    });
}
- (void)call:(pid_t)pid client:(NSString *)client name:(NSString *)name args:(NSDictionary *)args
   connected:(PZConnected)connected reply:(PZReply)reply {
    [self tick];
    if (_state==PZAgentOff) { reply(reject(@"off"));return; }
    if (_client && (![_client isEqual:client] || _pid!=pid)) { reply(reject(@"another_agent"));return; }
    if ([name isEqual:@"prizma_status"]) {reply([self status]);return;}
    if ([name isEqual:@"prizma_request_access"]) {
        if (_state!=PZAgentWaiting) {reply([self status]);return;}
        BOOL control=[args[@"mode"] isEqual:@"control"];
        if (control && !_screen.forwarding) {reply(reject(@"view_only"));return;}
        _state=PZAgentPending;
        _pid=pid;_client=[client copy];
        [self notify];
        reply([self status]);
        __weak PZAgentSession *weak=self;
        _ask(self.code,control,^(BOOL accepted) {
            PZAgentSession *s=weak;
            if (!s || s->_state!=PZAgentPending || ![s->_client isEqual:client]) return;
            if (!accepted || !s.secondsLeft || !s->_video || !s->_screen || atomic_load(&stopping) ||
                (control && (!s->_screen.forwarding || !s->_screen.agentNeutral))) { [s stop];return; }
            s->_expires=nowUS()+PZGrantSeconds*1000000ULL;
            s->_state=control ? PZAgentControl : PZAgentView;
            [s notify];
        });
        return;
    }
    if ([name isEqual:@"prizma_release"] && _client) {
        reply(@{@"ok":@YES,@"state":@"released"}); [self stop]; return;
    }
    if (!self.granted) { reply(reject(@"not_approved"));return; }
    if (_state==PZAgentControl && !_screen.forwarding) { reply(reject(@"view_only"));[self stop];return; }
    if (self.paused) { reply(reject(@"paused"));return; }
    if (_op) {reply(reject(@"busy"));return;}
    BOOL capture=[name isEqual:@"prizma_capture"];
    BOOL lookup=[name isEqual:@"prizma_find_text"];
    if (!capture) {
        if (!lookup && (_state!=PZAgentControl || !_screen.forwarding)) {reply(reject(@"view_only"));return;}
        if (!_frame || ![_frame isEqual:args[@"frame_id"]] || nowUS()-_frameTime>PZFrameSeconds*1000000ULL) {
            reply(reject(@"fresh_frame_required"));return;
        }
    }
    if (!capture && !lookup) {
        if (!_screen.agentNeutral) {reply(reject(@"input_busy"));return;}
        if ([args[@"x"] integerValue]>=_size.width || [args[@"y"] integerValue]>=_size.height ||
            [args[@"to_x"] integerValue]>=_size.width || [args[@"to_y"] integerValue]>=_size.height) {
            reply(reject(@"outside_image"));return;
        }
    }
    PZOperation *op=[PZOperation new];
    op.reply=reply;op.name=name;op.connected=connected;op.args=args;
    op.deadline=nowUS()+12000000;
    _op=op;
    if (lookup) { [self findText:op]; return; }
    _frame=nil;
    _approvedJPEG=nil;
    if (capture) { [self inspect:op capture:YES]; return; }
    op.button=[args[@"button"] isEqual:@"right"] ? BUTTON_RIGHT :
        [args[@"button"] isEqual:@"middle"] ? BUTTON_MIDDLE : BUTTON_LEFT;
    if ([name isEqual:@"prizma_type_text"]) {
        op.plan=[[RNTypingPlan alloc] initWithText:args[@"text"] russian:[args[@"layout"] isEqual:@"ru"]
            method:RNNoSwitch multiline:NO];
        op.args=nil;
        if (op.plan.problem || !op.plan.count || op.plan.switches) {
            _samples=nil;
            [self end:op result:reject(@"unsupported_text_for_layout")];return;
        }
    }
    [self inspect:op capture:NO];
}
@end
