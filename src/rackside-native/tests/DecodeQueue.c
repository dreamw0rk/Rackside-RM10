// SPDX-License-Identifier: GPL-3.0-or-later
// Real Moonlight queue and mutex, no sockets, no media or controller.
#include "Limelight-internal.h"
#define RNConfigureDecoderBurst TestConfig
#define RNTakeQueueCounts TestCounts
#define RN_DECODE_QUEUE_IMPL
#include "../DecodeQueue.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
static QUEUED_DECODE_UNIT units[128];
static LENTRY part;
static LINKED_BLOCKING_QUEUE q;
static int sendUnit(unsigned i,uint32_t n,uint64_t t,int bytes) {
    PQUEUED_DECODE_UNIT u=&units[i%128];
    *u=(QUEUED_DECODE_UNIT){.decodeUnit={.fullLength=bytes,.bufferList=&part,.frameNumber=n,.enqueueTimeUs=t}};
    return rnOfferDecodeUnit(&q,u);
}
static void openQ(bool enabled) {
    RNConfigureDecoderBurst(enabled);
    assert(!LbqInitializeLinkedBlockingQueue(&q,rnDecodeLimit()));
}
static void closeQ(void) {
    LbqSignalQueueShutdown(&q);
    LbqDestroyLinkedBlockingQueue(&q);
}
static void checks(void) {
    openQ(false);
    for (unsigned i=0;i<15;i++) assert(sendUnit(i,i,2000+i,1144)==LBQ_SUCCESS);
    assert(sendUnit(15,15,2030,1144)==LBQ_BOUND_EXCEEDED);
    assert(RNTakeQueueCounts().refused==1);
    closeQ();openQ(true);
    for(unsigned i=0;i<48;i++) assert(!sendUnit(i,UINT32_MAX-20+i,2000+35*i,1144));
    assert(LbqGetItemCount(&q)==48 && sendUnit(48,27,3700,1144)==LBQ_BOUND_EXCEEDED);
    RNQueueCounts s=RNTakeQueueCounts();assert(s.admitted==33 && s.refused==1);
    for(unsigned i=0;i<48;i++) {
        void *u=NULL;
        assert(!LbqPollQueueElement(&q,&u) && u==&units[i]);
    }
    assert(!LbqGetItemCount(&q));
    for(unsigned i=0;i<15;i++) assert(!sendUnit(i,i,1000+i,4096));
    assert(sendUnit(15,15,13001,1024)==LBQ_BOUND_EXCEEDED);
    assert(sendUnit(15,15,1016,RNDecodeBurstBytes)==LBQ_BOUND_EXCEEDED);
    assert(sendUnit(15,16,1016,1)==LBQ_BOUND_EXCEEDED);
    assert(sendUnit(15,15,900,1)==LBQ_BOUND_EXCEEDED);
    part.next=&part;
    assert(sendUnit(15,15,1016,1)==LBQ_BOUND_EXCEEDED);
    part.next=NULL;
    assert(!sendUnit(15,15,13000,512));
    LbqSignalQueueShutdown(&q);
    assert(sendUnit(16,16,13001,1)==LBQ_INTERRUPTED);
    closeQ();
    puts("Pinned queue: normal limit, capacity, age, bytes, fragments, order, wrap and shutdown OK");
}
int main(int argc,char **argv) {
    if (argc==1) { checks();return 0; }
    if (argc!=3 || strcmp(argv[1],"--timings")) return 2;
    int service=atoi(argv[2]);assert(service>=100 && service<=2000);
    uint32_t idx=0,n=0;uint64_t t=0,nextDue=0;
    int rc;
    bool opt=false;
    while((rc=scanf("%"SCNu32" %"SCNu64,&n,&t))==2) {
        if (!idx) openQ(opt);
        if (!n) { closeQ(); idx=0; nextDue=0; opt=true; continue; }
        while(LbqGetItemCount(&q) && t>=nextDue) {
            void *u=NULL;assert(!LbqPollQueueElement(&q,&u));
            nextDue+=(uint64_t)service;
        }
        if (!LbqGetItemCount(&q) && nextDue<t) nextDue=t;
        int result=sendUnit(idx++,n,t,1144);
        if (result==LBQ_BOUND_EXCEEDED) {
            printf("%s bound %u %"PRIu64"\n",opt?"catch":"regular",n,t);
            (void)LbqFlushQueueItems(&q);
        } else {
            assert(result==LBQ_SUCCESS);
            if(nextDue==t){void *u=NULL;assert(!LbqPollQueueElement(&q,&u));nextDue+=service;}
        }
    }
    if (idx) closeQ();
    return rc==EOF?0:2;
}
