// SPDX-License-Identifier: GPL-2.0
// Exercise exactly the asynchronous matching rule, including stripe boundaries.
#include <assert.h>
#include <stdio.h>
#include "../planes.h"
#include "async.h"
static uint8_t src[FP4*3], ref[FP4*3], dirty[NT4], expected[NT4];
static void check_mask(void){
    memset(dirty,0,sizeof(dirty));
    for(int n=0;n<4;n++){
        int first=NY4*n/4*TH4;
        int end=n==3?FH4:NY4*(n+1)/4*TH4;
        compare14(src,ref,dirty,first,end);
    }
    assert(!memcmp(dirty,expected,sizeof(expected)));
}
int main(void){
    for(int i=0;i<FP4*3;i++)src[i]=ref[i]=(uint8_t)(i*31+19);
    check_mask();
    for(int k=0;k<3;k++)for(int corner=0;corner<4;corner++){
        for(int i=0;i<NT4;i++){
            int x=i%NX4*TW4+((corner&1)?TW4-1:0);
            int top=i/NX4*TH4;
            int y=top+((corner&2)?rows4(top)-1:0);
            expected[i]=(i%3==k);
            if(expected[i])src[(y*FW4+x)*3+k]^=1;
        }
        check_mask();
        memcpy(src,ref,sizeof(src));
        memset(expected,0,sizeof(expected));
        check_mask();
    }
    puts("Exact RGB check passed for all channels, tile corners and restored frames");
}
