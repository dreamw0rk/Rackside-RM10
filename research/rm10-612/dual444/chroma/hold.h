// SPDX-License-Identifier: GPL-2.0
#pragma once
// Drop consumer ownership without offering retained RGB slots to the pump.
static inline unsigned hold14(Queue4 *q,int index,unsigned prior,unsigned keep){
    unsigned current=1u<<index;
    assert((keep&~(prior|current))==0 && !(current&prior) && __builtin_popcount(keep)<=2);
    unsigned release=(prior|current)&~keep;
    pthread_mutex_lock(&q->lock);
    assert(q->held==index && !((prior|current)&q->released));
    assert(q->latest.index<0 || !((prior|current)&(1u<<q->latest.index)));
    assert(q->spare.index<0 || !((prior|current)&(1u<<q->spare.index)));
    q->held=-1;
    q->released|=release;
    pthread_mutex_unlock(&q->lock);
    return keep;
}
