// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <QuartzCore/CAMetalDisplayLink.h>

// The link's delegate is weak. The thread retains only the loop and the
// link. Invalidation always happens on the thread that installed the link.
@interface DisplayLoop : NSObject
- (void)start:(CAMetalDisplayLink *)link;
- (void)updateRate:(CAFrameRateRange)range link:(CAMetalDisplayLink *)link;
- (void)stop;
@end

@implementation DisplayLoop {
    BOOL _stopped;
    CFRunLoopRef _loop;
}
- (void)start:(CAMetalDisplayLink *)link {
    NSThread *thread=[[NSThread alloc] initWithBlock:^{
        @autoreleasepool {
            NSRunLoop *run=NSRunLoop.currentRunLoop;
            [link addToRunLoop:run forMode:NSDefaultRunLoopMode];
            @synchronized (self) { self->_loop=CFRunLoopGetCurrent(); }
            for (;;) @autoreleasepool {
                @synchronized (self) { if (self->_stopped) break; }
                // Bound shutdown even if a stop raced with run-loop entry.
                CFRunLoopRunInMode(kCFRunLoopDefaultMode,0.05,true);
            }
            @synchronized (self) { self->_loop=NULL; }
            [link invalidate];
        }
    }];
    thread.qualityOfService=NSQualityOfServiceUserInteractive;
    thread.name=@"Prizma Metal";
    [thread start];
}
- (void)updateRate:(CAFrameRateRange)range link:(CAMetalDisplayLink *)link {
    @synchronized(self) {
        if (_stopped || !_loop) return;
        CFRunLoopPerformBlock(_loop,kCFRunLoopDefaultMode,^{ link.preferredFrameRateRange=range; });
        CFRunLoopWakeUp(_loop);
    }
}
- (void)stop {
    @synchronized (self) {
        _stopped=YES;
        if (_loop) CFRunLoopStop(_loop);
    }
}
@end
