// SPDX-License-Identifier: GPL-2.0
#include "desktop.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    Qualify4 q={0};
    uint64_t t=1;
    for(int i=0;i<90;i++,t+=16667)assert(!observe4(&q,1,17,t));
    assert(!observe4(&q,0,17,t));
    for(int i=0;i<29;i++,t+=16667)assert(!observe4(&q,1,(114+i)&127,t));
    assert(!observe4(&q,1,12,t+60000));
    for(int i=0;i<29;i++,t+=16667)assert(!observe4(&q,1,(118+i)&127,t));
    assert(observe4(&q,1,19,t));
    assert(!cadence4(t,t+16667,1));
    assert(!cadence4(t,t,0));
    assert(!cadence4(t,t+34000,0));
    assert(cadence4(t,t+16667,0));
    puts("desktop moving preamble, marker loss, frozen counter and frame cadence OK");
}
