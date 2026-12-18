// SPDX-License-Identifier: GPL-2.0
#include "../queue.h"
#include "hold.h"
#include <stdio.h>
int main(void){
    Queue4 q=QUEUE4_INIT;
    q.burst=1;
    unsigned available=(1u<<SLOTS4)-1, pins=0, last=0, consumed=0;
    int active=-1, pending=-1;
    Slot4 s;
    for(unsigned i=1;i<=100000;i++){
        assert(available && !(pins&available));
        int idx=__builtin_ctz(available);
        available^=1u<<idx;
        unsigned freed=publish4(&q,(Slot4){idx,i,16683ull*i});
        assert(!(freed&(pins|available)));
        available|=freed;
        if(i%8==0 || i%29==0)continue;
        do {
            assert(take4(&q,&s));
            assert(s.sequence>last && !(pins&(1u<<s.index)));
            last=s.sequence;
            consumed++;
            if(i%13==0){active=pending;pending=-1;}
            if(i%2==0 && pending<0)pending=s.index;
            if(i%113==0)active=pending=-1;
            unsigned keep=(active<0?0:1u<<active)|(pending<0?0:1u<<pending);
            pins=hold14(&q,s.index,pins,keep);
            assert(!(pins&(available|q.released)));
            assert(!(available&q.released));
            unsigned waiting=q.latest.index<0?0:1u<<q.latest.index;
            assert(!(waiting&(available|pins|q.released)));
            assert((available|pins|waiting|q.released)==(1u<<SLOTS4)-1);
        }while(q.latest.index>=0 && i%3==0);
    }
    assert(consumed+q.dropped+(q.latest.index>=0)+(q.spare.index>=0)==100000);
    assert(q.rescued && q.dropped);
    Queue4 gap=QUEUE4_INIT;
    gap.burst=1;
    assert(!publish4(&gap,(Slot4){1,1,1}));
    assert(publish4(&gap,(Slot4){2,2,35000})==2);
    assert(take4(&gap,&s) && s.index==2);
    printf("Bounded overrun, pins and expired frame OK (%u buffered, %u expired)\n",q.rescued,q.dropped);
}
