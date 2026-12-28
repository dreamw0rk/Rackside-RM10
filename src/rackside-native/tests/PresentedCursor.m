// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic video, real VideoToolbox and Metal presentation feedback.
// A nonactivating 64 x 36 pt corner panel ignores all mouse events.
// No pairing data, window capture, network or HID calls.
#import "Native.h"
#include <assert.h>
#include <mach/mach_time.h>
#include <os/lock.h>
#include <unistd.h>
bool measuring=false,indicator=false;
atomic_bool adaptive=false,stopping;
atomic_uint presented,applied,completed,colored;
enum { Span=360,MaxN=16000 };
static RNPoint path[Span];
static atomic_ullong arrivals[MaxN];
static atomic_uint recent;
static bool reverseOrder;
static atomic_bool lostDisplay;
static bool currentArm(unsigned n) {
    if (!n) return 0;
    unsigned i=(((n-1)/60)%4);
    return (i==1 || i==2)!=reverseOrder;
}
static unsigned findFrame(uint64_t arrival) {
    unsigned last=atomic_load(&recent);
    for(unsigned n=last;n && last-n<100;n--) if (atomic_load(&arrivals[n])==arrival) return n;
    return 0;
}
static os_unfair_lock guard=OS_UNFAIR_LOCK_INIT;
typedef struct { unsigned number;char key;uint64_t time;unsigned value; } Event;
static Event logbook[180000];
static unsigned used;
void stamp(char phase,unsigned number,uint64_t time,unsigned value) {
    if (phase=='R') { assert(number<MaxN); atomic_store(&arrivals[number],time);atomic_store(&recent,number); }
    if (!strchr("IRDKGPQCoXW",phase)) return;
    os_unfair_lock_lock(&guard);
    assert(used<180000);
    logbook[used++]=(Event){number,phase,time,value};
    os_unfair_lock_unlock(&guard);
}
#import "PointerMetal.h"

// All draw commands use the production queues. Only this test chooses the
// old or new GPU search, alternating ABBA in 60-frame blocks. The 360-frame
// fixture shifts by half an ABBA cycle on repeat, balancing every position.
static id<MTLComputePipelineState> originalStrict,originalFit;
static _Thread_local unsigned renderIndex;
static RNPointerProbes benchProbes(id<MTLCommandBuffer> command,
        id<MTLComputePipelineState> strict,id<MTLComputePipelineState> contour,
        id<MTLComputePipelineState> changes,id<MTLTexture> y,id<MTLTexture> uv,
        id<MTLTexture> prior,const RNPoint *points,unsigned count,id<MTLBuffer> hit,
        const RNPointerBatch *batch) {
    unsigned n=renderIndex;
    assert(n && count==16 && batch->fast);
    BOOL next=currentArm(n);
    stamp('W',n,nowUS(),next);
    [command addCompletedHandler:^(id<MTLCommandBuffer> b) {
        assert(b.status==MTLCommandBufferStatusCompleted);
        double offset=nowUS()-CACurrentMediaTime()*1e6;
        stamp('K',n,llround(b.GPUStartTime*1e6+offset),0);
        stamp('G',n,llround(b.GPUEndTime*1e6+offset),0);
    }];
    if (next) return RNProbeFrame(command,strict,contour,changes,y,uv,prior,points,count,hit,batch);

    // Reproduce the dispatch boundaries of 0.39. The remaining kernels,
    // image options, display budget and latency clock are the same.
    RNPointerProbes jobs={.started=YES};
    id<MTLComputeCommandEncoder> e=[command computeCommandEncoder];
    RNProbePointer(e,originalStrict,y,uv,points,count,hit,batch->enabled);
    [e endEncoding];
    e=[command computeCommandEncoder];
    jobs.flex=RNProbeLocalArrow(e,originalFit,y,uv,points,count,hit,batch);
    [e endEncoding];
    if (prior) {
        e=[command computeCommandEncoder];
        jobs.compared=RNProbeChange(e,changes,y,prior,points,count,hit);
        [e endEncoding];
    }
    return jobs;
}
#define RNProbeFrame benchProbes
#import "Video.m"
#undef RNProbeFrame

static void run(Video *video,NSData *data,const char *timing) {
    uint32_t count=0;
    assert(data.length>=8 && !memcmp(data.bytes,"RNB1",4));
    const uint8_t *bytes=data.bytes;
    memcpy(&count,bytes+4,4);
    assert(count==Span);
    unsigned off=8,offset[600],header[600][2];
    for(unsigned i=0;i<count;i++) {
        assert(off+8<data.length);
        memcpy(header[i],bytes+off,8);
        off+=8;
        offset[i]=off;
        assert(header[i][0] && header[i][0]<8388608 && header[i][1]<2);
        off+=header[i][0];
        assert(off<=data.length);
    }
    assert(header[0][1]);
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    FILE *clock=fopen(timing,"r");
    assert(clock);
    unsigned n=0,delay=0;
    uint64_t epoch=mach_absolute_time(), elapsed=250000,base=nowUS();
    while(fscanf(clock,"%u",&delay)==1) @autoreleasepool {
        if (atomic_load(&lostDisplay)) {
            fprintf(stderr,"Display asleep. Discard this run.\n");
            exit(30);
        }
        assert(delay<=500000 && n<15999);
        elapsed+=delay;
        unsigned idx=n%count;
        LENTRY block={.data=(char *)(bytes+offset[idx]),.length=(int)header[idx][0],.bufferType=BUFFER_TYPE_PICDATA};
        DECODE_UNIT unit={.frameNumber=++n,.frameType=header[idx][1]?FRAME_TYPE_IDR:FRAME_TYPE_PFRAME,
            .bufferList=&block,.fullLength=block.length};
        uint64_t due=epoch+elapsed*1000*tb.denom/tb.numer;
        // A single long mach_wait_until can overshoot by several ms on
        // an idle Mac. Halve the remaining sleep on the test producer only.
        // The last 100 us are bounded and never run in the shipping app.
        uint64_t fine=100000ULL*tb.denom/tb.numer;
        for (uint64_t current=mach_absolute_time();current<due;current=mach_absolute_time()) {
            uint64_t left=due-current;
            if (left>fine) mach_wait_until(current+left/2);
        }
        unit.receiveTimeUs=unit.enqueueTimeUs=nowUS();
        stamp('I',n,base+elapsed,0);
        assert([video receive:&unit]==DR_OK);
    }
    assert(feof(clock) && n>=720 && n%720==0);
    if (atomic_load(&lostDisplay) || CGDisplayIsAsleep(CGMainDisplayID())) exit(30);
    fclose(clock);
    [video finish];
    usleep(150000);
    os_unfair_lock_lock(&guard);
    for (unsigned i=0;i<used;i++) {
        Event e=logbook[i];
        printf("%c %u %llu %u\n",e.key,e.number,(unsigned long long)e.time,e.value);
    }
    os_unfair_lock_unlock(&guard);
    fflush(stdout);
}
@interface TestCursor : NSObject
@end
@implementation TestCursor {
    RNArrowHistory _history;
}
- (unsigned)pointerTargets:(RNPoint *)out size:(CGSize)size epoch:(uint64_t *)epoch
                   arrival:(uint64_t)arrival timing:(RNPointerBatch *)timing {
    unsigned n=findFrame(arrival);
    assert(n);renderIndex=n;
    uint64_t now=nowUS();
    *epoch=2;
    @synchronized(self) {
        *timing=(RNPointerBatch){.track=true,.enabled=true,.fast=true,.cover=true,
            .reference=_history.sample,.priorKind=_history.kind,.signature=RNArrowSignature(&_history,now)};
    }
    for (unsigned i=0;i<16;i++) {
        out[i]=path[(n-1+Span+3-i)%Span];
        timing->sent[i]=arrival-1000-i*8333;
    }
    return 16;
}
- (void)cursorProbe:(RNArrowLocation)where kind:(RNPointerKind)kind local:(BOOL)local
           tracking:(BOOL)tracking epoch:(uint64_t)epoch arrival:(uint64_t)arrival {
    unsigned n=findFrame(arrival);
    @synchronized(self) {
        if (arrival<=_history.received) {stamp('o',n,nowUS(),0);return;}
        RNObservePointer(&_history,where,kind,arrival);
    }
    stamp('C',n,nowUS(),kind|(local?16u:0u));
}
- (void)recordTrip:(RNPointerTrip)trip epoch:(uint64_t)epoch { stamp('X',findFrame(trip.received),trip.shown,trip.fromChange); }
@end
int main(int argc,char **argv) {
    if (argc!=4 || (strcmp(argv[1],"ABBA") && strcmp(argv[1],"BAAB"))) return 1;
    @autoreleasepool {
        reverseOrder=!strcmp(argv[1],"BAAB");
        if (CGDisplayIsAsleep(CGMainDisplayID())) return 30;
        // Prevent idle sleep only for the duration of this visible test.
        // Never wake a sleeping display. A manual sleep invalidates the run.
        id activity=[NSProcessInfo.processInfo beginActivityWithOptions:NSActivityIdleDisplaySleepDisabled
            reason:@"Prizma synthetic display timing"];
        [NSWorkspace.sharedWorkspace.notificationCenter addObserverForName:NSWorkspaceScreensDidSleepNotification
            object:nil queue:nil usingBlock:^(NSNotification *note){atomic_store(&lostDisplay,true);}];
        FILE *f=fopen("path.dat","rb");assert(f);
        assert(fread(path,sizeof(path[0]),Span,f)==Span);fclose(f);
        [NSApplication sharedApplication];[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];[NSApp finishLaunching];
        NSRect vf=NSScreen.mainScreen.visibleFrame;
        NSRect bounds=NSMakeRect(NSMaxX(vf)-68,NSMinY(vf)+4,64,36);
        NSPanel *panel=[[NSPanel alloc] initWithContentRect:bounds styleMask:NSWindowStyleMaskNonactivatingPanel|NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        panel.ignoresMouseEvents=YES;panel.hidesOnDeactivate=NO;panel.restorable=NO;panel.hasShadow=NO;
        panel.collectionBehavior=NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorCanJoinAllSpaces;
        panel.level=NSFloatingWindowLevel;panel.opaque=YES;
        CAMetalLayer *layer=[CAMetalLayer layer];
        NSView *canvas=[[NSView alloc] initWithFrame:panel.contentView.bounds];
        canvas.layer=layer;canvas.wantsLayer=YES;
        [panel.contentView addSubview:canvas];[panel orderFrontRegardless];[CATransaction flush];
        Video *v=[[Video alloc] initWithLayer:layer policy:RNCatchUp120];assert(v);
        [v setWireFPS:120];[v setDisplayFPS:120];[v setImageFlags:RNTextColorFlag|RNSpatialFlag|50];[v observePresentation:YES];
        TestCursor* __attribute__((objc_precise_lifetime)) obj=[TestCursor new];
        v.pointerScreen=(id)obj;
        NSURL *url=[NSURL fileURLWithPath:[NSFileManager.defaultManager.currentDirectoryPath stringByAppendingPathComponent:@"reference.metallib"]];
        id<MTLLibrary> lib=[layer.device newLibraryWithURL:url error:NULL];
        originalStrict=[layer.device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"pointerProbe"] error:NULL];
        originalFit=[layer.device newComputePipelineStateWithFunction:[lib newFunctionWithName:@"findLocalArrow"] error:NULL];
        assert(originalStrict && originalFit);
        NSSize pixels=CGSizeMake(1920,1080);
        v.sizeChanged=^(CGSize actual){ layer.drawableSize=pixels; };
        layer.drawableSize=pixels;
        CGColorSpaceRef space=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        layer.colorspace=space;
        CGColorSpaceRelease(space);
        fprintf(stderr,"Opaque=%d vsync=%d rate=%ld active=%d\n",layer.opaque,layer.displaySyncEnabled,NSScreen.mainScreen.maximumFramesPerSecond,NSApp.active);
        NSData *data=[NSData dataWithContentsOfFile:@(argv[2])];assert(data);
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
            @autoreleasepool {run(v,data,argv[3]);dispatch_async(dispatch_get_main_queue(),^{[panel orderOut:nil];[NSProcessInfo.processInfo endActivity:activity];exit(0);});}
        });
        [NSApp run];
    }
    return 2;
}
