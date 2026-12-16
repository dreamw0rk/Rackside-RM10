// SPDX-License-Identifier: GPL-3.0-or-later
// Included by Bench.m. A single AppKit Space keeps transitions outside
// all timed ranges, including between the A/B trials.
#import "Surface.h"

@interface RNBenchSpace : NSObject <NSWindowDelegate>
@property (strong) NSWindow *window;
@property (strong) NSArray<NSString *> *runs;
@property (strong) NSRunningApplication *previous;
@property unsigned frames, index;
@property BOOL entered, finished, disturbed;
@end

@implementation RNBenchSpace
- (void)leave:(int)code {
    if (self.finished) return;
    self.finished=YES;
    BOOL restore=NSApp.active;
    [self.window orderOut:nil];
    if (restore && !self.previous.terminated &&
        self.previous.processIdentifier!=NSRunningApplication.currentApplication.processIdentifier)
        [self.previous activateWithOptions:0];
    exit(code);
}
- (void)windowWillExitFullScreen:(NSNotification *)n { [self leave:15]; }
- (void)windowDidFailToEnterFullScreen:(NSWindow *)w { [self leave:16]; }
- (BOOL)windowShouldClose:(NSWindow *)w { [self leave:17]; return YES; }
- (void)windowDidResignKey:(NSNotification *)n { if (_entered) _disturbed=YES; }
- (void)windowDidChangeOcclusionState:(NSNotification *)n {
    if (_entered && !(_window.occlusionState&NSWindowOcclusionStateVisible)) _disturbed=YES;
}
- (void)windowDidEnterFullScreen:(NSNotification *)notification {
    if (self.entered) return;
    self.entered=YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,300*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        [self next];
    });
}
- (unsigned)flags:(NSView *)view {
    return (unsigned)((_window.styleMask&NSWindowStyleMaskFullScreen)!=0)
        | ((_window.isOnActiveSpace!=0)<<1)
        | (((_window.occlusionState&NSWindowOcclusionStateVisible)!=0)<<2)
        | (view.layer.isOpaque<<3) | (_window.isOpaque<<4)
        | ((_window.contentView==view)<<5) | (_disturbed<<6)
        | ((_window.isKeyWindow && NSApp.active)<<7);
}
- (void)next {
    if (_index>=_runs.count) { [self leave:0]; return; }
    NSArray<NSString *> *args=[_runs[_index] componentsSeparatedByString:@","];
    if (args.count!=3 || ![@[@"screen120",@"screen80",@"screen60",@"fixed",@"spare",@"reserve",@"predict",@"surface"] containsObject:args[0]] ||
        !timeline(args[1],_frames+Warmup+Cooldown)) { [self leave:12]; return; }
    BOOL surface=[args[0] isEqual:@"surface"];
    unsigned phase=(unsigned)args[2].integerValue;
    if (phase>20000) { [self leave:13]; return; }
    setenv("RM10_VARIANT",rnConfigureScreen(args[0]).UTF8String,1);
    NSSize size=_window.contentView.bounds.size;
    NSView *view=[[NSView alloc] initWithFrame:NSMakeRect(0,0,size.width,size.height)];
    CAMetalLayer *layer=[CAMetalLayer layer];
    view.layer=layer;
    view.wantsLayer=YES;
    if (surface) {
        RNInstallSurface(_window,view);
    } else {
        // Match 0.4's normal content view, centered video and hidden siblings.
        NSView *container=[[NSView alloc] initWithFrame:view.frame];
        _window.backgroundColor=[NSColor colorWithSRGBRed:0.055 green:0.069 blue:0.095 alpha:1];
        _window.contentView=container;
        NSRect fit=RNImageRect(container.bounds);
        view.frame=NSMakeRect(round(fit.origin.x),round(fit.origin.y),
                              round(fit.size.width),round(fit.size.height));
        [container addSubview:view];
        for (unsigned i=0;i<2;++i) {
            NSView *hidden=[NSView new];
            hidden.hidden=YES;
            [container addSubview:hidden];
        }
    }
    [CATransaction flush];
    [self.window makeFirstResponder:view];
    unsigned idx=_index;
    os_unfair_lock_lock(&eventLock); used=0; os_unfair_lock_unlock(&eventLock);
    _disturbed=NO;
    Video *player=[[Video alloc] initWithLayer:layer];
    if (!player) { [self leave:14]; return; }
    rnStartProbe(_window);
    NSSize points=_window.contentView.bounds.size;
    stamp('W',0,nowUS(),(unsigned)_window.screen.maximumFramesPerSecond);
    stamp('w',0,nowUS(),(unsigned)points.width<<16 | (unsigned)points.height);
    stamp('w',1,nowUS(),(unsigned)view.bounds.size.width<<16 | (unsigned)view.bounds.size.height);
    stamp('s',0,nowUS(),[self flags:view]);
    fprintf(stderr,"SPACE %u %ld %u\n",idx,(long)_window.windowNumber,[self flags:view]);
    fflush(stderr);
    printf("BEGIN %u\n",idx); fflush(stdout);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
        @autoreleasepool {
            int code=run(player,self.frames,phase);
            dispatch_async(dispatch_get_main_queue(),^{
                if (code) { [self leave:code]; return; }
                printf("s 1 %llu %u\nEND %u\n",(unsigned long long)nowUS(),[self flags:view],idx);
                fflush(stdout);
                self.index++;
                // Let the previous display link invalidate on this run loop.
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW,120*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
                    [self next];
                });
            });
        }
    });
}
- (void)start {
    NSScreen *screen=NSScreen.mainScreen;
    self.window=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,960,600)
        styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskResizable|NSWindowStyleMaskMiniaturizable
        backing:NSBackingStoreBuffered defer:NO screen:screen];
    _window.title=@"Rackside Bench";
    _window.releasedWhenClosed=NO;
    _window.restorable=NO;
    _window.titlebarAppearsTransparent=YES;
    _window.backgroundColor=NSColor.blackColor;
    _window.collectionBehavior=NSWindowCollectionBehaviorFullScreenPrimary;
    _window.delegate=self;
    [_window center];
    [NSApp activate];
    [_window makeKeyAndOrderFront:nil];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,200*NSEC_PER_MSEC),dispatch_get_main_queue(),^{
        [self.window toggleFullScreen:nil];
    });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,5*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        if (!self.entered) [self leave:18];
    });
}
@end
