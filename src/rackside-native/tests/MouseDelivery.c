// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic data only. Compile the pinned input stream with a local sink
// in place of all control sends. No capture, UI events or network sockets.
#include "Limelight-internal.h"
#include <mach/mach_time.h>
#include <pthread/qos.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#undef NDEBUG
#include <assert.h>
int AppVersionQuad[4];LiLogMessage LogMessageCb;

static int recordPoint(unsigned char*,unsigned int,uint8_t,uint32_t,bool);
static void noFlush(void) {}
static bool offlineControl(void){return false;}
#define sendInputPacketOnControlStream recordPoint
#define flushInputOnControlStream noFlush
#define isControlDataInTransit offlineControl
#include <InputStream.c>
static uint64_t submitted[50000],taken[50000],intended[50000];
static int deliveries,lastNumber,order[16],orderCount;
static bool testButtons;
static int recordPoint(unsigned char *d,unsigned int len,uint8_t channel,uint32_t flags,bool more){
    assert(len>=sizeof(NV_INPUT_HEADER));
    if(testButtons && len==sizeof(NV_MOUSE_BUTTON_PACKET)) {
        const NV_MOUSE_BUTTON_PACKET *p=(const void *)d;
        if(p->header.magic==LE32(MOUSE_BUTTON_DOWN_EVENT_MAGIC) || p->header.magic==LE32(MOUSE_BUTTON_UP_EVENT_MAGIC)){
            assert(orderCount<16 && p->button==BUTTON_LEFT && flags==ENET_PACKET_FLAG_RELIABLE);
            order[orderCount++]=p->header.magic==LE32(MOUSE_BUTTON_DOWN_EVENT_MAGIC)?-1:-2;
            return 0;
        }
    }
    if (len!=sizeof(NV_ABS_MOUSE_MOVE_PACKET))return 0;
    NV_ABS_MOUSE_MOVE_PACKET *p=(void*)d;
    if (p->header.magic!=LE32(MOUSE_MOVE_ABS_MAGIC))return 0;
    int n=BE16(p->x)+1920*BE16(p->y);
    assert(n>=0 && n<50000 && channel==CTRL_CHANNEL_MOUSE && flags==ENET_PACKET_FLAG_RELIABLE);
    assert(n>lastNumber);
    lastNumber=n;
    if (testButtons) { assert(orderCount<16);order[orderCount++]=n; }
    taken[n]=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
    deliveries++;return 0;
}
static int cmp(const void *a,const void *b) {
    uint64_t x=*(uint64_t*)a,y=*(uint64_t*)b;
    return (x>y)-(x<y);
}
static void bench(int hz,int count,int jitter,int mode) {
    memset(taken,0,sizeof taken);deliveries=0;lastNumber=-1;RNMouseDeliveryMode(mode,true);
    assert(!initializeInputStream());assert(!startInputStream());
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    uint64_t base=mach_absolute_time()+30000000ull*tb.denom/tb.numer;
    uint64_t tick=1000000000ull/hz;
    unsigned late=0;
    for(int n=0;n<count;n++) {
        uint64_t target=base+(tick*n+(jitter&&n%8==6 ? tick-150000 : 0))*tb.denom/tb.numer;
        mach_wait_until(target);
        uint64_t now=mach_absolute_time();
        if (now>target+(tick/2)*tb.denom/tb.numer)late++;
        submitted[n]=clock_gettime_nsec_np(CLOCK_MONOTONIC_RAW);
        assert(!LiSendMousePositionEvent(n%1920,n/1920,1920,1080));
    }
    stopInputStream();destroyInputStream();
    unsigned z=0;
    for (int n=0;n<count;n++)if(taken[n]){assert(taken[n]>=submitted[n]);intended[z++]=taken[n]-submitted[n];}
    assert((int)z==deliveries && z && taken[count-1]);
    qsort(intended,z,sizeof(*intended),cmp);
    RNMouseDeliveryStats report=RNMouseDeliveryTotals();assert(report.reports==z);RNMouseDeliveryMode(false,false);
    printf("%d %d %d %d %d %u %.1f %.1f %.1f %.1f\n",mode,hz,jitter,count,deliveries,late,
        intended[z/2]/1000.,intended[(z*95-1)/100]/1000.,intended[(z*99-1)/100]/1000.,intended[z-1]/1000.);
    fflush(stdout);
}
static void verifyOrdering(int fast) {
    lastNumber=-1;testButtons=true;orderCount=0;
    RNMouseDeliveryMode(fast,true);
    assert(!initializeInputStream() && !startInputStream());
    assert(!LiSendMousePositionEvent(11,0,1920,1080));
    assert(!LiSendMouseButtonEvent(BUTTON_ACTION_PRESS,BUTTON_LEFT));
    assert(!LiSendMousePositionEvent(12,0,1920,1080));
    assert(!LiSendMousePositionEvent(13,0,1920,1080));
    assert(!LiSendMouseButtonEvent(BUTTON_ACTION_RELEASE,BUTTON_LEFT));
    assert(!LiSendMousePositionEvent(14,0,1920,1080));
    stopInputStream();destroyInputStream();
    assert(orderCount==5 || orderCount==6);
    assert(order[0]==11 && order[1]==-1 && order[orderCount-3]==13 &&
           order[orderCount-2]==-2 && order[orderCount-1]==14);
    if(orderCount==6)assert(order[2]==12);
    assert(RNMouseDeliveryTotals().reports==(unsigned)(orderCount-2));
    RNMouseDeliveryMode(fast,false);
    assert(!RNMouseDeliveryTotals().reports && !RNMouseDeliveryTotals().delays);
    assert(LiSendMousePositionEvent(0,0,1920,1080)==-2);
    testButtons=false;
}
static void verifyClock(void) {
    assert(RNMouseAdvanceUS(0,1000501)==1001000);
    uint64_t next=0,now=200000;
    for(unsigned i=0;i<100000;i++) {
        unsigned wait=RNMouseWaitUS(next,now);
        assert(wait==(i<2?0:1000));
        now+=wait;
        next=RNMouseAdvanceUS(next,now);
        assert(next<=now+2000);
    }
    assert(!RNMouseWaitUS(next,now+500000));
    uint64_t due=0;
    for (unsigned j=0;j<20000;j++) {
        uint64_t tick=1000000ull+j*1000ull+((j*131u)%850u);
        assert(!RNMouseWaitUS(due,tick));
        due=RNMouseAdvanceUS(due,tick);
    }
    assert(RNMouseAdvanceUS(next,now+500000)==now+501000);
}
int main(int argc,char **argv){
    AppVersionQuad[3]=-1;
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE,0);
    assert(argc==1 || (argc==2 && !strcmp(argv[1],"--bench")));
    verifyClock();
    for (unsigned mode=0;mode<=1;mode++) for (unsigned i=0;i<30;i++) verifyOrdering(mode);
    fprintf(stderr,"Ordered move, press, drag, release and final position, teardown, reset and 100000 rate decisions OK\n");
    if (argc==1) return 0;
    for(int i=0;i<4;i++) {
        int mode=(int[]){0,1,1,0}[i];
        for(int k=0;k<5;k++){
            int rate=(int[]){125,240,500,1000,4000}[k];
            bench(rate,rate,0,mode);
            bench(rate,rate,1,mode);
        }
    }
    return 0;
}
