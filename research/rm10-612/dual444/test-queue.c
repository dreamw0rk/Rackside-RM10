// SPDX-License-Identifier: GPL-2.0
#include "queue.h"
#include <stdio.h>
#include <sched.h>
static Queue4 q=QUEUE4_INIT;
static unsigned contents[SLOTS4], taken;
static void *consumer(void *arg){
    (void)arg;
    Slot4 s;unsigned prev=0;
    while(take4(&q,&s)){
        assert(s.sequence>prev && contents[s.index]==s.sequence);
        prev=s.sequence;
        if(!(prev%3))sched_yield();
        assert(contents[s.index]==prev);
        release4(&q,s.index);
        taken++;
    }
    return NULL;
}
int main(void){
    pthread_t t;
    // Two releases before the next publish: an old frame while the
    // incoming completion is pending, then the incoming frame.
    Queue4 test=QUEUE4_INIT;
    Slot4 s;
    assert(!publish4(&test,(Slot4){1,1,0}) && take4(&test,&s));
    assert(!publish4(&test,(Slot4){2,2,0}));
    release4(&test,1);
    assert(take4(&test,&s));
    release4(&test,2);
    assert(publish4(&test,(Slot4){3,3,0})==6);
#ifdef RM10_ASYNC444
    q.burst=1;
#endif
    assert(!pthread_create(&t,NULL,consumer,NULL));
    unsigned available=(1u<<SLOTS4)-1;
    for(unsigned i=1;i<=100000;i++){
        assert(available);
        int n=__builtin_ctz(available);
        available&=~(1u<<n);
        contents[n]=i;
        unsigned free_mask=publish4(&q,(Slot4){n,i,i});
        assert(!(available&free_mask));
        available|=free_mask;
        if(!(i%4))sched_yield();
    }
    close4(&q);
    assert(!pthread_join(t,NULL));
    assert(taken && taken+q.dropped+(q.latest.index>=0)+(q.spare.index>=0)==100000);
    puts("100000 ownership transfers verified");
}
