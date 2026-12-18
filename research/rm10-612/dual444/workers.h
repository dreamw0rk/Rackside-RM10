// SPDX-License-Identifier: GPL-2.0
// Four fixed stripes. The owner is worker zero and finishes the MPP sync.
// A snapshot points only at the idle slot, never the encoder's in-flight data.
#pragma once
enum { WORKERS4=4 };
static struct {
    pthread_barrier_t start,finish;
    pthread_t workers[WORKERS4-1];
    const uint8_t *rgb,*ref;
    uint8_t *base,*side;
    uint8_t dirty[NT4];
} pool4;
#ifdef RM10_ASYNC444
static int inline15;
static uint64_t finished15[WORKERS4];
#endif
static void run4(int n){
    int first=NY4*n/WORKERS4*TH4;
    int end=n+1==WORKERS4?FH4:NY4*(n+1)/WORKERS4*TH4;
#ifdef ASYNC444
    if(compare_rgb14){
#ifdef RM10_ASYNC444
        if(inline15){
#ifdef RM10_OVERLAP444
            wait_visible4(&visible4,current14);
#endif
            first=NY4*(n-1)/(WORKERS4-1)*TH4;
            end=n==WORKERS4-1?FH4:NY4*n/(WORKERS4-1)*TH4;
            compare14(pool4.rgb,pool4.ref,pool4.dirty,first,end);
            finished15[n]=au_clock();
            return;
        }
#endif
#ifdef RM10_ASYNC444
        if(cache->compact){
            match15(&cache->patterns,pool4.rgb,pool4.ref,pool4.dirty,first,end);
            return;
        }
#endif
        compare14(pool4.rgb,pool4.ref,pool4.dirty,first,end);
        return;
    }
#endif
#ifdef CHROMA_NPU
    if(pool4.rgb==(const uint8_t*)np14.ptr){
        arrange14(pool4.side,pool4.ref,pool4.dirty,first,end);
        return;
    }
#endif
    stripe4(pool4.rgb,pool4.base,pool4.side,pool4.ref,pool4.dirty,first,end);
}
static void *worker4(void *arg){
    for(;;){
        pthread_barrier_wait(&pool4.start);
        if(!pool4.rgb)return NULL;
        run4((int)(intptr_t)arg);
        pthread_barrier_wait(&pool4.finish);
    }
}
static void init4(void){
    CHECK4(!pthread_barrier_init(&pool4.start,NULL,WORKERS4));
    CHECK4(!pthread_barrier_init(&pool4.finish,NULL,WORKERS4));
    for(int i=1;i<WORKERS4;i++)CHECK4(!pthread_create(&pool4.workers[i-1],NULL,worker4,(void *)(intptr_t)i));
}
static void stop4(void){
    pool4.rgb=NULL;
    pthread_barrier_wait(&pool4.start);
    for(int i=1;i<WORKERS4;i++)CHECK4(!pthread_join(pool4.workers[i-1],NULL));
    pthread_barrier_destroy(&pool4.start);
    pthread_barrier_destroy(&pool4.finish);
}
static unsigned convert4(const uint8_t *rgb,uint8_t *base,uint8_t *side,const uint8_t *ref,uint8_t *mask){
    pool4.rgb=rgb;pool4.base=base;pool4.ref=ref;pool4.side=side;
    memset(pool4.dirty,0,sizeof(pool4.dirty));
    pthread_barrier_wait(&pool4.start);
    run4(0);
    pthread_barrier_wait(&pool4.finish);
    if(!ref)return 0;
    unsigned count=0;
    for(int i=0;i<NT4;i++)if(!pool4.dirty[i]){
        grid_set(mask,i,1);
        count++;
    }
    return count;
}
