// SPDX-License-Identifier: GPL-3.0-or-later
#include "../Pointer.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    RNPointerTrail t={0};
    RNPoint points[RNPointerCapacity];
    assert(!RNReadTrail(&t,points,2304,1440,1));
    RNRecordPoint(&t,4,7,2304,1440,20);
    RNRecordPoint(&t,20,19,2304,1440,5000000);
    RNRecordPoint(&t,21,20,2304,1440,5000500);
    assert(RNReadTrail(&t,points,2304,1440,5000900)==2);
    assert(points[0].x==21 && points[1].x==4);
    assert(RNReadTrail(&t,points,2304,1440,5130001)==1);
    for(int i=0;i<5000;i++)RNRecordPoint(&t,i%2304,300,2304,1440,6000000+i*500);
    assert(RNReadTrail(&t,points,2304,1440,8500000)==RNPointerCapacity);
    assert(points[0].x==4999%2304 && points[0].y==300);
    assert(!RNReadTrail(&t,points,1920,1080,8500001));
    uint64_t epoch=t.epoch;
    RNRecordPoint(&t,1919,1079,1920,1080,8500002);
    assert(t.epoch!=epoch && RNReadTrail(&t,points,1920,1080,8500003)==1);
    RNRecordPoint(&t,1920,0,1920,1080,8500004);
    assert(!RNReadTrail(&t,points,1920,1080,8500005));
    puts("Pointer history, expiry, resize, bounds and coalescing OK");
}
