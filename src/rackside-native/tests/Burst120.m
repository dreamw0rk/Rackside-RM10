// SPDX-License-Identifier: GPL-3.0-or-later
// Headless: real VideoToolbox, production Video.m and an unattached Metal layer.
// No socket, remote screen, paired app, input or AppKit window.
#ifdef RN_QUEUE_REPLAY
#include "Limelight-internal.h"
#define RN_DECODE_QUEUE_IMPL
#define RNConfigureDecoderBurst TestConfig
#define RNTakeQueueCounts TestCounts
#include "../DecodeQueue.h"
#undef NDEBUG
#endif
#import "Native.h"
#include <assert.h>
#include <mach/mach_time.h>
#include <os/lock.h>
#include <unistd.h>
bool measuring=true,indicator=false;
atomic_bool adaptive=false,stopping;
atomic_uint presented,applied,completed,colored;
static os_unfair_lock guard=OS_UNFAIR_LOCK_INIT;
typedef struct { unsigned number;char key;uint64_t time;unsigned value; } Event;
static Event logbook[90000];
static unsigned used;
void stamp(char phase,unsigned number,uint64_t time,unsigned value) {
    if (!strchr("IRDAaKGbP",phase)) return;
    os_unfair_lock_lock(&guard);
    assert(used<90000);
    logbook[used++]=(Event){number,phase,time,value};
    os_unfair_lock_unlock(&guard);
}
#ifdef RN_QUEUE_REPLAY
#include "QueueReplay.inc"
#endif
static void run(Video *video,NSData *data,const char *timing) {
    uint32_t count=0;
    assert(data.length>=8 && !memcmp(data.bytes,"RNB1",4));
    const uint8_t *bytes=data.bytes;
    memcpy(&count,bytes+4,4);
    assert(count>0 && count<=600);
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
#ifdef RN_QUEUE_REPLAY
    startReplay(video);
#endif
    unsigned n=0,delay=0;
    uint64_t epoch=mach_absolute_time(), elapsed=250000,base=nowUS();
    while(fscanf(clock,"%u",&delay)==1) @autoreleasepool {
        assert(delay<=500000 && n<9000);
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
        stamp('I',n,base+elapsed,0);
#ifdef RN_QUEUE_REPLAY
        offerReplay(&unit);
#else
        assert([video receive:&unit]==DR_OK);
#endif
    }
    assert(feof(clock) && n>120);
    fclose(clock);
#ifdef RN_QUEUE_REPLAY
    drainReplay(n);
#endif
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
int main(int argc,char **argv) {
    if (argc!=4 || (strcmp(argv[1],"reserve") && strcmp(argv[1],"catch"))) return 2;
    @autoreleasepool {
        unsetenv("RM10_PACE");unsetenv("RM10_VARIANT");unsetenv("RM10_SYNC");
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        [NSApp finishLaunching];
        NSData * __attribute__((objc_precise_lifetime)) data=[NSData dataWithContentsOfFile:@(argv[2])];
        CAMetalLayer *layer=[CAMetalLayer layer];
        layer.frame=CGRectMake(0,0,1920,1080);
        RNDisplayPolicy policy=!strcmp(argv[1],"catch")?RNCatchUp120:RNReserve;
#ifdef RN_QUEUE_REPLAY
        // Isolate the decode queue. Hold renderer policy constant in both arms.
        RNConfigureDecoderBurst(policy==RNCatchUp120);
        policy=RNCatchUp120;
#endif
        Video *video=[[Video alloc] initWithLayer:layer policy:policy];
        assert(video);
        [video setDisplayFPS:120];
        [video setWireFPS:120];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
            @autoreleasepool {run(video,data,argv[3]); exit(0);}
        });
        [NSApp run];
    }
    return 1;
}
