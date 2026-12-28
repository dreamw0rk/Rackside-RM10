// SPDX-License-Identifier: GPL-3.0-or-later
// Test-only, one stream per process. All blocks borrow the immutable clip
// retained by the producer until after the consumer is drained.
static LINKED_BLOCKING_QUEUE replayQueue;
static QUEUED_DECODE_UNIT units[9001];
static LENTRY parts[9001];
static dispatch_semaphore_t drained;
static unsigned peak,refused,submitted;
static uint64_t waitMax;

static void startReplay(Video *video) {
    assert(!LbqInitializeLinkedBlockingQueue(&replayQueue,rnDecodeLimit()));
    drained=dispatch_semaphore_create(0);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE,0),^{
        void *p=NULL;
        while (LbqWaitForQueueElement(&replayQueue,&p)==LBQ_SUCCESS) @autoreleasepool {
            PDECODE_UNIT unit=&((PQUEUED_DECODE_UNIT)p)->decodeUnit;
            uint64_t wait=nowUS()-unit->enqueueTimeUs;
            if (wait>waitMax) waitMax=wait;
            assert([video receive:unit]==DR_OK);
            submitted++;
        }
        dispatch_semaphore_signal(drained);
    });
}
static void offerReplay(PDECODE_UNIT unit) {
    // The first refusal ends this arm. Simulating a missing P-frame
    // without the real server's recovery stream would not be meaningful.
    if (refused) return;
    unsigned n=unit->frameNumber;
    assert(n>0 && n<=9000);
    units[n].decodeUnit=*unit;
    parts[n]=*unit->bufferList;
    units[n].decodeUnit.bufferList=&parts[n];
    units[n].decodeUnit.receiveTimeUs=units[n].decodeUnit.enqueueTimeUs=nowUS();
    int rc=rnOfferDecodeUnit(&replayQueue,&units[n]);
    if (rc==LBQ_BOUND_EXCEEDED) { refused=n;return; }
    assert(rc==LBQ_SUCCESS);
    unsigned count=LbqGetItemCount(&replayQueue);
    if (count>peak) peak=count;
}
static void drainReplay(unsigned n) {
    LbqSignalQueueDrain(&replayQueue);
    assert(!dispatch_semaphore_wait(drained,dispatch_time(DISPATCH_TIME_NOW,10*NSEC_PER_SEC)));
    assert(!LbqDestroyLinkedBlockingQueue(&replayQueue));
    RNQueueCounts c=RNTakeQueueCounts();
    assert(submitted==(refused?refused-1:n) && c.refused==(unsigned)(refused!=0));
    fprintf(stderr,"limit=%u scheduled=%u submitted=%u peak=%u maxwait_us=%llu first_refusal=%u extra=%u\n",
        (unsigned)rnDecodeLimit(),n,submitted,peak,(unsigned long long)waitMax,refused,c.admitted);
}
