// SPDX-License-Identifier: GPL-2.0
#include "../queue.h"
#include "hold.h"
#include <stdio.h>
int main(void){
    Queue4 q=QUEUE4_INIT;
    unsigned available=63,pins=0;
    int ref=-1,pending=-1;
    unsigned n=0;
    for(unsigned i=1;i<100000;i++){
        assert(available && !(available & pins));
        int next=__builtin_ctz(available);
        available&=~(1u<<next);
        available|=publish4(&q,(Slot4){next,i,i});
        if(i%7==0)continue;
        Slot4 in;
        assert(take4(&q,&in) && in.index==next);
        if(i%13==0){ref=pending;pending=-1;}
        if(i%2==0 && pending<0)pending=next;
        if(i%127==0)ref=pending=-1;
        unsigned retain=(ref<0?0:1u<<ref)|(pending<0?0:1u<<pending);
        pins=hold14(&q,next,pins,retain);
        assert((pins|available|q.released)==63);
        assert(!(pins&(available|q.released)));
        n++;
    }
    printf("RGB pin, retirement and phase reset: %u transfers\n",n);
}
