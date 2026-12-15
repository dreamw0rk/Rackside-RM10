// SPDX-License-Identifier: GPL-2.0
// Only the camera thread queues buffers. A slot has a single owner. The
// consumer may hold one, and at most one completion waits for the consumer.
#pragma once
#include <pthread.h>
#include <stdint.h>
#include <assert.h>
enum { SLOTS4=6 };
typedef struct {int index;unsigned sequence;uint64_t stamp;} Slot4;
typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t ready;
    Slot4 latest;
    int held;unsigned released;int closed;
    unsigned dropped;
} Queue4;
#define QUEUE4_INIT {PTHREAD_MUTEX_INITIALIZER,PTHREAD_COND_INITIALIZER,{-1,0,0},-1,0,0,0}
// Return the set of slots to recycle. The kernel never sees a slot while
// the worker is reading it, including on wake-up races and shutdown.
static inline unsigned publish4(Queue4 *q,Slot4 in){
    pthread_mutex_lock(&q->lock);
    assert(in.index>=0 && in.index<SLOTS4 && in.index!=q->held &&
           in.index!=q->latest.index && !(q->released & (1u<<in.index)));
    unsigned free_mask=q->released;
    q->released=0;
    if(q->latest.index>=0){free_mask|=1u<<q->latest.index;q->dropped++;}
    q->latest=in;
    pthread_cond_signal(&q->ready);
    pthread_mutex_unlock(&q->lock);
    return free_mask;
}
static inline int take4(Queue4 *q,Slot4 *out){
    pthread_mutex_lock(&q->lock);
    assert(q->held<0);
    while(!q->closed && q->latest.index<0)pthread_cond_wait(&q->ready,&q->lock);
    int used=!q->closed;
    if(used){
        *out=q->latest;
        q->held=out->index;
        q->latest.index=-1;
    }
    pthread_mutex_unlock(&q->lock);
    return used;
}
static inline void release4(Queue4 *q,int index){
    pthread_mutex_lock(&q->lock);
    assert(q->held==index && index>=0 && !(q->released & (1u<<index)));
    q->released|=1u<<index;
    q->held=-1;
    pthread_mutex_unlock(&q->lock);
}
static inline void close4(Queue4 *q){
    pthread_mutex_lock(&q->lock);
    q->closed=1;
    pthread_cond_broadcast(&q->ready);
    pthread_mutex_unlock(&q->lock);
}
