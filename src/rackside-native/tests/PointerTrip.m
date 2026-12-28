// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic NV12, real Metal probe, presentation timestamps, simulated local
// events and *only* fake LiSend functions. No KVM, GUI automation or socket.
#import "Video.m"
#include <assert.h>
#include <stdio.h>
bool measuring=false,indicator=false;
atomic_bool adaptive=false,stopping;
atomic_uint presented,applied,completed,colored;
enum { TripCount=18, TestWidth=1920, TestHeight=1080 };
static atomic_ullong onscreen[TripCount+2],decoded[TripCount+2],received[TripCount+2];
static unsigned lastX,lastY;
static BOOL nonstandard;
static uint64_t sent;
void stamp(char phase,unsigned n,uint64_t t,unsigned v) {
    if (n>TripCount+1) return;
    if (phase=='P') atomic_store(&onscreen[n],t);
    if (phase=='R') atomic_store(&received[n],t);
    if (phase=='D') atomic_store(&decoded[n],t);
}
int LiSendMousePositionEvent(short x,short y,short w,short h) {
    assert(w==TestWidth && h==TestHeight);lastX=x;lastY=y;sent=nowUS();return 0;
}
int LiSendKeyboardEvent(short k,char a,char m) { abort(); }
int LiSendMouseButtonEvent(char action,int b) { abort(); }
int LiSendHighResHScrollEvent(short x) { abort(); }
int LiSendHighResScrollEvent(short y) { abort(); }

@interface TimingScreen : Screen
@property (atomic) uint64_t trip,lastProbe;
@property (atomic) BOOL relocated;
@end
@implementation TimingScreen
- (BOOL)active { return self.forwarding; }
- (NSPoint)convertPoint:(NSPoint)p fromView:(NSView *)v { return p; }
- (void)cursorProbe:(RNArrowLocation)location kind:(RNPointerKind)kind local:(BOOL)local
           tracking:(BOOL)tracking epoch:(uint64_t)epoch arrival:(uint64_t)arrival {
    [super cursorProbe:location kind:kind local:local tracking:tracking epoch:epoch arrival:arrival];
    self.relocated=local;
    self.lastProbe=arrival;
}
- (void)recordTrip:(RNPointerTrip)t epoch:(uint64_t)epoch {
    [super recordTrip:t epoch:epoch];
    self.trip=t.shown-t.sent;
}
@end
@interface TestMove : NSObject
@property NSPoint locationInWindow;
@end
@implementation TestMove
@end
static CVPixelBufferRef arrowFrame(int x,int y) {
    CVPixelBufferRef pix=NULL;
    const char *glyph[]={
        "#","##","#.#","#..#","#...#","#....#","#.....#","#......#","#.......#",
        "#........#","#.........#","#..........#","#.....######","#..#..#","#.# #..#",
        "##  #..#","#    #..#","     #..#","      ##"
    };
    assert(!CVPixelBufferCreate(NULL,TestWidth,TestHeight,kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
        (__bridge CFDictionaryRef)@{(id)kCVPixelBufferIOSurfacePropertiesKey:@{},
        (id)kCVPixelBufferMetalCompatibilityKey:@YES},&pix));
    CVPixelBufferLockBaseAddress(pix,0);
    uint8_t *base=CVPixelBufferGetBaseAddressOfPlane(pix,0);
    size_t stride=CVPixelBufferGetBytesPerRowOfPlane(pix,0);
    memset(base,128,stride*TestHeight);
    memset(CVPixelBufferGetBaseAddressOfPlane(pix,1),128,CVPixelBufferGetBytesPerRowOfPlane(pix,1)*(TestHeight/2));
    if (nonstandard) {
        // A deliberately different silhouette, hotspot and compressed
        // two-tone edge. It cannot pass the strict local cursor mask.
        for (int j=0;j<23;j++) for (int i=0;i<19;i++) {
            if ((j<=16 && i*5<=4*j) || (j>12 && i>=j/3 && i<=j/3+3))
                base[(y+j-1)*stride+x+i+1]=(i==0 || j==0 || i*5>4*j-6)?225:32;
        }
    } else for(int j=0;j<19;j++) for(int i=0;glyph[j][i];i++)
        if(glyph[j][i]!=' ') base[(y+j)*stride+x+i]=glyph[j][i]=='#'?16:235;
    CVPixelBufferUnlockBaseAddress(pix,0);
    return pix;
}
static void pump(double seconds) {
    [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}
static RNPoint target(unsigned i) {
    return i?(RNPoint){115+85*i,115+(i%6)*120}:(RNPoint){100,TestHeight-100};
}
// Export only the artificial arrow on a neutral surface to a local encoder.
static void generate(void) {
    for (unsigned i=0;i<=TripCount;i++) {
        RNPoint p=target(i);
        CVPixelBufferRef image=arrowFrame(p.x,p.y);
        CVPixelBufferLockBaseAddress(image,kCVPixelBufferLock_ReadOnly);
        for (unsigned plane=0;plane<2;plane++) {
            uint8_t *base=CVPixelBufferGetBaseAddressOfPlane(image,plane);
            size_t stride=CVPixelBufferGetBytesPerRowOfPlane(image,plane);
            for (unsigned y=0;y<(TestHeight>>plane);y++)
                assert(fwrite(base+y*stride,1,TestWidth,stdout)==TestWidth);
        }
        CVPixelBufferUnlockBaseAddress(image,kCVPixelBufferLock_ReadOnly);
        CVPixelBufferRelease(image);
    }
}
static void submit(Video *video,FILE *file,unsigned number) {
    uint32_t n=0,key=0;
    assert(fread(&n,4,1,file)==1 && n>0 && n<8388608 && fread(&key,4,1,file)==1);
    NSMutableData *data=[NSMutableData dataWithLength:n];
    assert(fread(data.mutableBytes,1,n,file)==n);
    LENTRY part={.data=data.mutableBytes,.length=(int)n,.bufferType=BUFFER_TYPE_PICDATA};
    DECODE_UNIT unit={.frameNumber=number,.frameType=key?FRAME_TYPE_IDR:FRAME_TYPE_PFRAME,
        .bufferList=&part,.fullLength=(int)n};
    assert([video receive:&unit]==DR_OK);
}
// Keep the real measurement target one confirmed display step behind
// the newest synthetic hand position. The final frame catches up.
static int lagTest(Video *player,TimingScreen *v,TestMove *event,FILE *clip) {
    uint64_t submitted[TripCount+1]={0};
    v.localCursor=YES;
    unsigned checked=0,moved=0,raw=0;
    for(unsigned i=0;i<=TripCount;i++) @autoreleasepool {
        if(i==0) {
            RNPoint anchor=target(0);
            event.locationInWindow=NSMakePoint(anchor.x,TestHeight-anchor.y);
            [v mouseMoved:(id)event];
            submitted[0]=sent;
            pump(.014);
        }
        if(i<TripCount) {
            RNPoint next=target(i+1);
            event.locationInWindow=NSMakePoint(next.x,TestHeight-next.y);
            [v mouseMoved:(id)event];
            submitted[i+1]=sent;
            pump(.009);
        }
        v.trip=0;v.lastProbe=0;
        submit(player,clip,i+1);
        uint64_t arrival=atomic_load(&received[i+1]);
        for(unsigned j=0;j<60 && v.lastProbe!=arrival;j++) pump(.002);
        uint64_t shown=atomic_load(&onscreen[i+1]);
        if(!shown) { assert(!v.lastProbe);continue; }
        assert(v.lastProbe==arrival);
        if(v.relocated) {
            assert(i>=2 && i<TripCount);
            moved++;
        }
        if(v.trip) {
            // The local destination was submitted later. It must never
            // move the starting point of the raw HDMI latency calculation.
            long long error=(long long)v.trip-(long long)(shown-submitted[i]);
            assert(i>0 && error>=0 && error<500);
            if(i<TripCount) assert(submitted[i+1]>submitted[i]+4000);
            raw++;
        }
        checked++;
    }
    assert(getc(clip)==EOF);fclose(clip);
    printf("Delayed HEVC: alternate=%d shown=%u moved=%u raw=%u last=%d\n",
        nonstandard,checked,moved,raw,v.relocated);
    assert(!v.relocated && checked>=16 && moved>=8 && raw>=12);
    v.forwarding=NO;
    [player finish];
    return 0;
}
int main(int argc,char **argv) {
    @autoreleasepool {
        nonstandard=getenv("PZ_SYNTHETIC_SHAPE")!=NULL;
        if (argc==2 && !strcmp(argv[1],"--nv12")) { generate();return 0; }
        FILE *clip=argc==2?fopen(argv[1],"rb"):NULL;
        if (argc>2 || (argc==2 && !clip)) return 2;
        if (clip) {
            char magic[4];uint32_t count;
            assert(fread(magic,4,1,clip)==1 && !memcmp(magic,"RNB1",4));
            assert(fread(&count,4,1,clip)==1 && count==TripCount+1);
        }
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        NSRect vf=NSScreen.mainScreen.visibleFrame;
        NSPanel *panel=[[NSPanel alloc] initWithContentRect:NSMakeRect(NSMaxX(vf)-146,NSMinY(vf)+4,144,81)
            styleMask:NSWindowStyleMaskNonactivatingPanel|NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
        panel.ignoresMouseEvents=YES;panel.hidesOnDeactivate=NO;panel.restorable=NO;panel.hasShadow=NO;
        panel.collectionBehavior=NSWindowCollectionBehaviorFullScreenAuxiliary|NSWindowCollectionBehaviorCanJoinAllSpaces;
        panel.level=NSFloatingWindowLevel;
        CAMetalLayer *layer=[CAMetalLayer layer];
        NSView *canvas=[[NSView alloc] initWithFrame:panel.contentView.bounds];
        canvas.layer=layer;canvas.wantsLayer=YES;
        [panel.contentView addSubview:canvas];[panel orderFrontRegardless];
        Video *player=[[Video alloc] initWithLayer:layer policy:RNCatchUp120]; assert(player);
        layer.drawableSize=CGSizeMake(TestWidth,TestHeight);[player setWireFPS:120];[player setDisplayFPS:120];[player observePresentation:YES];
        TimingScreen *v=[[TimingScreen alloc] initWithFrame:NSMakeRect(0,0,TestWidth,TestHeight)];
        v.videoSize=CGSizeMake(TestWidth,TestHeight);v.forwarding=YES;v.localCursor=NO;v.measurePointer=YES;
        v.fastPointer=getenv("PZ_TEST_FAST_POINTER")!=NULL;
        player.pointerScreen=v;
        TestMove *event=[TestMove new];
        if (getenv("PZ_TEST_LAG") && clip) {
            int rc=lagTest(player,v,event,clip);
            [panel orderOut:nil];return rc;
        }
        event.locationInWindow=NSMakePoint(100,100);
        [v mouseMoved:(id)event];
        if (clip) submit(player,clip,1);
        pump(.12);
        if (clip) assert(atomic_load(&decoded[1]) && !v.motionReading.count);
        unsigned passed=0,covered=0;
        for (unsigned i=1;i<=TripCount;i++) @autoreleasepool {
            if (i==TripCount/2+1) {
                v.localCursor=YES;
                // Changing cursor mode resets the trail. Supply a fresh
                // stationary anchor before the first measured displacement.
                RNPoint old=target(i-1);
                event.locationInWindow=NSMakePoint(old.x,TestHeight-old.y);
                [v mouseMoved:(id)event];
                pump(.025);
            }
            if (nonstandard) {
                // Repeat the previous shape as an idle source does between
                // user moves. This reference is never scored as a new move.
                RNPoint old=target(i-1);
                MetalFrame *baseline=[MetalFrame new];
                baseline->image=arrowFrame(old.x,old.y);
                baseline->arrival=nowUS();
                [player enqueue:baseline];
                pump(.016);
            }
            RNPoint point=target(i);
            unsigned x=point.x,y=point.y,frame=i+(clip!=NULL);
            MetalFrame *m=clip ? nil : [MetalFrame new];
            if (m) { m->image=arrowFrame(x,y);m->number=frame; }
            event.locationInWindow=NSMakePoint(x,TestHeight-y);
            v.trip=0;
            [v mouseMoved:(id)event];
            assert(lastX==x && lastY==y);
            unsigned delay=(unsigned[]){12,35,66}[(i-1)%3];
            pump(delay/1000.);
            if (clip) submit(player,clip,frame);
            else { m->arrival=nowUS();[player enqueue:m]; }
            for(int j=0;j<50 && !v.trip;j++)pump(.003);
            uint64_t arrival=clip?atomic_load(&received[frame]):m->arrival;
            uint64_t shown=atomic_load(&onscreen[frame]);
            if (clip) assert(atomic_load(&decoded[frame])>=arrival && arrival>sent);
            if (!shown) { printf("n=%u missing_feedback\n",i);continue; }
            assert(shown>=sent && v.trip);
            uint64_t observed=shown-sent;
            long long error=(long long)v.trip-(long long)observed;
            printf("n=%u target=%u feed=%llu display=%llu measured=%llu error=%lld\n",i,delay,
                (unsigned long long)(arrival-sent),(unsigned long long)observed,(unsigned long long)v.trip,error);
            assert(error>=0 && error<500);
            passed++;
            if (v.localCursor) covered++;
        }
        [panel orderOut:nil];
        if (clip) { assert(getc(clip)==EOF);fclose(clip);puts("HEVC I/P frames decoded using Video.m OK"); }
        RNMotionReading report=v.motionReading;
        assert(report.count==passed);
        assert(report.moves==TripCount && report.probed>=passed);
        if (nonstandard) assert(report.changed==passed);
        printf("Same-position checks fast=%u count=%u relocated=%u\n",v.fastPointer,report.checked,report.local);
        // The position in these frames already agrees with the latest
        // command. A duplicate local drawing would be a regression.
        assert(report.checked>=covered && !report.local);
        printf("Sample sources: moves=%u probes=%u shape=%u changes=%u\n",report.moves,
            report.probed,report.count-report.changed,report.changed);
        v.forwarding=NO;assert(!v.measurePointer && !v.motionReading.count);
        [player finish];
        printf("Verified %u of %d actual presentation marks, no real input. Median %.3f ms, p95 %.3f ms\n",passed,TripCount,report.median,report.p95);
        printf("Confirmed with remote cursor %u, with local cursor %u\n",passed-covered,covered);
        return passed>=15 && covered>=7 && passed-covered>=7 ? 0 : 8;
    }
}
