// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone runner. Links Video.m and Apple frameworks only, no live client.
#import "Native.h"
#include <os/lock.h>
#include <mach/mach_time.h>
#include <sys/resource.h>
#include <unistd.h>

bool measuring=true,indicator=false;
atomic_bool adaptive=true,stopping;
atomic_uint presented,applied,completed,colored;
typedef struct { uint64_t us; unsigned n,value; char phase; } Event;
enum { MaxEvents=65536, MaxFrames=180, Warmup=120, Cooldown=12 };
static Event events[MaxEvents];
static unsigned used;
static os_unfair_lock eventLock=OS_UNFAIR_LOCK_INIT;
void stamp(char phase,unsigned n,uint64_t t,unsigned value) {
    os_unfair_lock_lock(&eventLock);
    if (used<MaxEvents) events[used++]=(Event){t,n,value,phase};
    os_unfair_lock_unlock(&eventLock);
}

#import "ScreenProbe.h"

typedef struct { uint32_t size,key; const uint8_t *data; } RNBPicture;
static RNBPicture clip[MaxFrames];
static uint64_t offsets[1500];

static BOOL parse(NSData *blob) {
    const uint8_t *p=blob.bytes;
    size_t left=blob.length;
    if (left<8 || memcmp(p,"RNB1",4)) return NO;
    uint32_t num;
    memcpy(&num,p+4,4);
    if (num!=MaxFrames) return NO;
    left-=8; p+=8;
    for (unsigned i=0;i<MaxFrames;i++) {
        uint32_t h[2];
        if (left<8) return NO;
        memcpy(h,p,8);
        p+=8; left-=8;
        if (h[0]<6 || h[0]>8388608 || h[0]>left || h[1]>1 || (!i && !h[1])) return NO;
        clip[i]=(RNBPicture){h[0],h[1],p};
        p+=h[0]; left-=h[0];
    }
    return !left;
}

// Artificial contention, exclusively for the hold control. Occupy one extra
// slot for 6 ms independently of the actual draw. Do not present or render
// into this spare drawable. Drain its autorelease pool before the next call.
static BOOL hold;
void rnTestHold(CAMetalLayer *layer,unsigned n) {
    if (!hold || n%60<10 || n%60>=18) return;
    @autoreleasepool {
        uint64_t start=nowUS();
        id<CAMetalDrawable> extra=[layer nextDrawable];
        if (!extra) return;
        stamp('h',n,nowUS(),(unsigned)(nowUS()-start));
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW,6*NSEC_PER_MSEC),
                       dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
            stamp('e',n,nowUS(),extra!=nil);
        });
    }
}

static BOOL timeline(NSString *name,unsigned count) {
    hold=[name isEqual:@"hold"];
    if (hold) name=@"steady";
    if ([name isEqual:@"burst"]) {
        // One close pair every 33.37 ms. Same average rate as steady.
        for (unsigned i=0;i<count;i++) offsets[i]=((uint64_t)(i&~1u)*1001000+30)/60 + (i&1)*3500;
        return YES;
    }
    if ([name isEqual:@"steady"]) {
        for (unsigned i=0;i<count;i++) offsets[i]=((uint64_t)i*1001000+30)/60;
        return YES;
    }
    if (![name isEqual:@"cachea23"] && ![name isEqual:@"basec23"]) return NO;
    NSString *path=[NSBundle.mainBundle pathForResource:name ofType:@"us"];
    NSString *s=path ? [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:NULL] : nil;
    NSArray<NSString *> *deltas=[s componentsSeparatedByString:@"\n"];
    if (deltas.count<count) return NO;
    for (unsigned i=1;i<count;i++) {
        NSInteger v=deltas[i-1].integerValue;
        if (v<0 || v>250000) return NO;
        offsets[i]=offsets[i-1]+v;
    }
    return offsets[count-1]>=12000*(count-1) && offsets[count-1]<25000*(count-1);
}

static uint64_t cpuUS(void) {
    struct rusage u={0};
    getrusage(RUSAGE_SELF,&u);
    return (u.ru_utime.tv_sec+u.ru_stime.tv_sec)*1000000ull+u.ru_utime.tv_usec+u.ru_stime.tv_usec;
}

static int run(Video *video,unsigned count,unsigned phase) {
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    uint64_t wait=200000+phase;
    uint64_t epoch=mach_absolute_time()+wait*1000*tb.denom/tb.numer;
    uint64_t base=nowUS()+wait;
    // Shorten the final sleep, bounding timer coalescing without a spin loop.
    const uint64_t early=2000000ull*tb.denom/tb.numer, fine=200000ull*tb.denom/tb.numer;
    uint64_t cpu=0;
    // One deadline per picture. Never accumulate time spent by the decoder.
    for (unsigned j=0;j<count+Warmup+Cooldown;j++) @autoreleasepool {
        RNBPicture frame=clip[j%MaxFrames];
        LENTRY part={.data=(char *)frame.data,.length=frame.size,.bufferType=BUFFER_TYPE_PICDATA};
        DECODE_UNIT unit={.frameNumber=j+1,.frameType=frame.key ? FRAME_TYPE_IDR : FRAME_TYPE_PFRAME,
                          .fullLength=frame.size,.bufferList=&part};
        uint64_t deadline=epoch+offsets[j]*1000*tb.denom/tb.numer;
        if (mach_absolute_time()+early<deadline) mach_wait_until(deadline-early);
        if (mach_absolute_time()+fine<deadline) mach_wait_until(deadline-fine);
        while (mach_absolute_time()<deadline) mach_wait_until(deadline);
        if (j==Warmup) cpu=cpuUS();
        if (j==Warmup+count) stamp('C',0,nowUS(),(unsigned)(cpuUS()-cpu));
        stamp('I',j+1,base+offsets[j],j>=Warmup && j<Warmup+count);
        if ([video receive:&unit]!=DR_OK) return 10;
    }
    [video finish];
    usleep(200000);
    if (requestedHz) dispatch_sync(dispatch_get_main_queue(),^{ rnStopProbe(); });
    os_unfair_lock_lock(&eventLock);
    unsigned n=used;
    os_unfair_lock_unlock(&eventLock);
    if (n==MaxEvents) return 11;
    for (unsigned i=0;i<n;i++) {
        Event e=events[i];
        printf("%c %u %llu %u\n",e.phase,e.n,(unsigned long long)e.us,e.value);
    }
    fflush(stdout);
    return 0;
}

#import "FullWindow.h"

int main(int argc,const char **argv) {
    @autoreleasepool {
        if (argc>=4 && !strcmp(argv[1],"--space")) {
            unsigned frames=(unsigned)atoi(argv[2]);
            if (frames<60 || frames>1200 || argc>35) return 2;
            unsetenv("RM10_SYNC"); unsetenv("RM10_CPU"); unsetenv("RM10_COMPUTE");
            setenv("RM10_PACE","both",1);
            NSString *path=[NSBundle.mainBundle pathForResource:@"scene" ofType:@"rnb"];
            NSData * __attribute__((objc_precise_lifetime)) blob=path?[NSData dataWithContentsOfFile:path]:nil;
            if (!parse(blob)) return 3;
            [NSApplication sharedApplication];
            RNBenchSpace * __attribute__((objc_precise_lifetime)) runner=[RNBenchSpace new];
            runner.previous=NSWorkspace.sharedWorkspace.frontmostApplication;
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            [NSApp finishLaunching];
            runner.frames=frames;
            NSMutableArray *entries=[NSMutableArray array];
            for (int i=3;i<argc;i++) [entries addObject:@(argv[i])];
            runner.runs=entries;
            dispatch_async(dispatch_get_main_queue(),^{ [runner start]; });
            [NSApp run];
            return 7;
        }
        if (argc!=6) {
            fprintf(stderr,"usage: RacksideBench PROFILE FRAMES TIMING small|native|full PHASE_US\n");
            return 2;
        }
        NSString *policy=@(argv[1]),*size=@(argv[4]);
        unsigned count=(unsigned)atoi(argv[2]),phase=(unsigned)atoi(argv[5]);
        if (count<60 || count>1200 || phase>20000 ||
            ![@[@"small",@"native",@"full"] containsObject:size] ||
            ![@[@"screen120",@"screen80",@"screen60",@"stock",@"plain",@"spare",@"reserve",@"predict",@"sync",@"triple",@"pool",@"tuned",@"fixed",@"adaptive",@"link",@"link_sync"] containsObject:policy]) return 2;
        for (NSString *k in @[@"RM10_SYNC",@"RM10_PACE",@"RM10_CPU",@"RM10_COMPUTE",@"RM10_VARIANT"])
            unsetenv(k.UTF8String);
        setenv("RM10_PACE", [policy isEqual:@"plain"]?"activity":"both",1);
        setenv("RM10_VARIANT",rnConfigureScreen(policy).UTF8String,1);
        if ([policy isEqual:@"sync"]) setenv("RM10_SYNC","1",1);
        NSString *path=[NSBundle.mainBundle pathForResource:@"scene" ofType:@"rnb"];
        NSData * __attribute__((objc_precise_lifetime)) blob=path?[NSData dataWithContentsOfFile:path]:nil;
        if (!parse(blob) || !timeline(@(argv[3]),count+Warmup+Cooldown)) return 3;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        NSScreen *screen=NSScreen.mainScreen;
        if (!screen) return 4;
        CGFloat width=[size isEqual:@"full"]?MIN(screen.frame.size.width,screen.frame.size.height*1.6):
                      [size isEqual:@"native"]?2304/screen.backingScaleFactor:288;
        NSRect rect=NSMakeRect(0,0,width,width/1.6);
        NSPanel *panel=[[NSPanel alloc] initWithContentRect:rect
            styleMask:NSWindowStyleMaskNonactivatingPanel|NSWindowStyleMaskBorderless
            backing:NSBackingStoreBuffered defer:NO];
        panel.ignoresMouseEvents=YES; panel.hidesOnDeactivate=NO;
        panel.restorable=NO; panel.hasShadow=NO; panel.opaque=YES;
        panel.collectionBehavior=NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorCanJoinAllSpaces;
        panel.backgroundColor=NSColor.blackColor;
        NSView *view=[[NSView alloc] initWithFrame:rect];
        CAMetalLayer *layer=[CAMetalLayer layer];
        view.layer=layer; view.wantsLayer=YES;
        [panel.contentView addSubview:view];
        if ([size isEqual:@"small"]) [panel setFrameOrigin:screen.visibleFrame.origin];
        else [panel setFrameOrigin:NSMakePoint(NSMidX(screen.frame)-width/2,NSMidY(screen.frame)-width/3.2)];
        panel.level=NSFloatingWindowLevel;
        [panel orderFrontRegardless];
        Video *video=[[Video alloc] initWithLayer:layer];
        if (!video) return 5;
        rnStartProbe(panel);
        stamp('W',0,nowUS(),(unsigned)screen.maximumFramesPerSecond);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
            @autoreleasepool {
                int rc=run(video,count,phase);
                dispatch_async(dispatch_get_main_queue(),^{ [panel orderOut:nil]; exit(rc); });
            }
        });
        [NSApp run];
        return 7;
    }
}
