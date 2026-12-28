// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

// The default 15-picture limit remains in place for ordinary video.
// The Mac's optional 120 Hz mode may use spare slots only for a small,
// contiguous batch that was already assembled within the last 12 ms.
enum { RNDecodeNormal=15, RNDecodeBurst=48, RNDecodeBurstAgeUS=12000,
       RNDecodeBurstBytes=1024*1024, RNDecodeBurstFragments=2048 };
typedef struct { unsigned admitted, refused; } RNQueueCounts;
void RNConfigureDecoderBurst(bool enabled);
RNQueueCounts RNTakeQueueCounts(void);

#ifdef RN_DECODE_QUEUE_IMPL
#include <stdatomic.h>
static bool rnDecodeBurst;
static atomic_uint rnAdmitted,rnRefused;

RNQueueCounts RNTakeQueueCounts(void) {
    return (RNQueueCounts){atomic_exchange(&rnAdmitted,0),atomic_exchange(&rnRefused,0)};
}
void RNConfigureDecoderBurst(bool enabled) {
    // Only called before LiStartConnection, while the worker is stopped.
    rnDecodeBurst=enabled;
    (void)RNTakeQueueCounts();
}
static inline int rnDecodeLimit(void) {
    return rnDecodeBurst ? RNDecodeBurst : RNDecodeNormal;
}
static bool rnSmallBatch(PLINKED_BLOCKING_QUEUE queue,PQUEUED_DECODE_UNIT next) {
    // Caller holds queue->mutex. Never dereference a queued item after
    // releasing it. Bound work even if a frame has many tiny fragments.
    unsigned bytes=0,fragments=0,count=0;
    uint32_t prior=0;
    uint64_t now=next->decodeUnit.enqueueTimeUs;
    PLINKED_BLOCKING_QUEUE_ENTRY item=queue->head;
    for (;;) {
        PQUEUED_DECODE_UNIT frame=item ? (PQUEUED_DECODE_UNIT)item->data : next;
        if (!frame || ++count>RNDecodeBurst) return false;
        PDECODE_UNIT du=&frame->decodeUnit;
        if (!du->bufferList || du->fullLength<=0 || (unsigned)du->fullLength>RNDecodeBurstBytes-bytes ||
            now<du->enqueueTimeUs || now-du->enqueueTimeUs>RNDecodeBurstAgeUS ||
            (count>1 && (uint32_t)du->frameNumber-prior!=1u)) return false;
        prior=(uint32_t)du->frameNumber;
        bytes+=(unsigned)du->fullLength;
        for (PLENTRY part=du->bufferList;part;part=part->next)
            if (++fragments>RNDecodeBurstFragments) return false;
        if (!item) return true;
        item=item->flink;
    }
}
static int rnOfferDecodeUnit(PLINKED_BLOCKING_QUEUE q,PQUEUED_DECODE_UNIT next) {
    bool extension=false;
    // Only the video producer can add items, under the depacketizer's
    // stateLock. The consumer can only shorten this queue between locks.
    if (rnDecodeBurst && LbqGetItemCount(q)>=RNDecodeNormal) {
        PltLockMutex(&q->mutex);
        int count=LbqGetItemCount(q);
        bool stopped=q->shutdown || q->draining;
        bool allowed=stopped || count<RNDecodeNormal ||
            (count<RNDecodeBurst && rnSmallBatch(q,next));
        PltUnlockMutex(&q->mutex);
        if (!allowed) {
            atomic_fetch_add(&rnRefused,1);
            return LBQ_BOUND_EXCEEDED;
        }
        extension=!stopped && count>=RNDecodeNormal;
    }
    int result=LbqOfferQueueItem(q,next,&next->entry);
    if (result==LBQ_BOUND_EXCEEDED) atomic_fetch_add(&rnRefused,1);
    else if (result==LBQ_SUCCESS && extension) atomic_fetch_add(&rnAdmitted,1);
    return result;
}
#endif
