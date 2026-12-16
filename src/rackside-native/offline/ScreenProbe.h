// SPDX-License-Identifier: GPL-3.0-or-later
// Include only in the offline runner. All AppKit access is on the main thread.
// The timer observes framebuffer changes without creating another display link.
static dispatch_source_t pollTimer;
static NSScreen *watchedScreen;
static NSWindow *watchedWindow;
static unsigned requestedHz;
enum { RNPeriodUS=2000 };

unsigned rnBenchRate(void) { return requestedHz; }

static void rnClockPair(unsigned index) {
    // CACurrentMediaTime counts awake time. nowUS may include sleep. Choose
    // the tightest bracket as a diagnostic. Compare G/P and screen events
    // on the raw host clock to avoid inter-clock drift during a run.
    uint64_t cost=UINT64_MAX,mid=0,host=0;
    for (unsigned i=0;i<9;i++) {
        uint64_t a=nowUS();
        uint64_t ref=llround(CACurrentMediaTime()*1e6);
        uint64_t b=nowUS();
        if (b-a<cost) { cost=b-a; mid=a+(b-a)/2; host=ref; }
    }
    stamp('o',index,mid,(unsigned)cost);
    stamp('c',index,host,0);
}

static NSString *rnConfigureScreen(NSString *policy) {
    requestedHz=[policy isEqual:@"screen120"] ? 120 : [policy isEqual:@"screen60"] ? 60 :
                [policy isEqual:@"screen80"] ? 80 : 0;
    return requestedHz ? @"fixed" : policy;
}

static void rnStartProbe(NSWindow *window) {
    if (!requestedHz) return;
    NSCAssert(NSThread.isMainThread && !pollTimer,@"invalid screen probe");
    watchedWindow=window;
    watchedScreen=window.screen;
    rnClockPair(0);
    stamp('b',0,nowUS(),requestedHz);
    stamp('b',1,nowUS(),(unsigned)llround(watchedScreen.minimumRefreshInterval*1e6));
    stamp('b',2,nowUS(),(unsigned)llround(watchedScreen.maximumRefreshInterval*1e6));
    stamp('b',3,nowUS(),(unsigned)llround(watchedScreen.displayUpdateGranularity*1e6));
    stamp('b',4,nowUS(),RNPeriodUS);
    pollTimer=dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER,0,0,dispatch_get_main_queue());
    dispatch_source_set_timer(pollTimer,DISPATCH_TIME_NOW,RNPeriodUS*NSEC_PER_USEC,100*NSEC_PER_USEC);
    __block unsigned index=0;
    __block BOOL changed=NO;
    dispatch_source_set_event_handler(pollTimer,^{
        double a=CACurrentMediaTime();
        double raw=watchedScreen.lastDisplayUpdateTimestamp;
        double end=CACurrentMediaTime();
        // Keep repeats, missing values and read duration for the offline audit.
        uint64_t sample=isfinite(raw) && raw>0 ? llround(1e6*raw) : 0;
        stamp('l',++index,llround(1e6*end),(unsigned)llround(1e6*(end-a)));
        stamp('u',index,sample,0);
        if (index%100==0 && watchedWindow.screen!=watchedScreen) changed=YES;
        if (changed) stamp('x',index,llround(1e6*end),1);
    });
    dispatch_resume(pollTimer);
}

static void rnStopProbe(void) {
    if (!pollTimer) return;
    dispatch_source_cancel(pollTimer);
    pollTimer=nil;
    rnClockPair(1);
    stamp('b',5,nowUS(),watchedWindow.screen==watchedScreen && watchedScreen!=nil);
    watchedScreen=nil;
    watchedWindow=nil;
}
