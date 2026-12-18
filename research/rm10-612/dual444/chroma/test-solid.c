// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stdio.h>
#include "../planes.h"
#include "solid.h"
#include "async.h"
static Solid15 index_data;
static uint8_t prior[FP4*3],live[FP4*3],actual[NT4],expected[NT4],side[FN4],full[FN4];
static void compare(void){
    memset(actual,0,sizeof(actual));
    memset(expected,0,sizeof(expected));
    compare14(live,prior,expected,0,FH4);
    for(int n=0;n<4;n++){
        int end=n==3?FH4:NY4*(n+1)/4*TH4;
        match15(&index_data,live,prior,actual,NY4*n/4*TH4,end);
    }
    assert(!memcmp(actual,expected,NT4));
}
int main(void){
    for(int i=0;i<FH4*NX4;i++)for(int j=0;j<192;j++){
        // The two solid colors collide, one segment has a single internal edit.
        const uint8_t colors[]={13,211,190,66,180,190};
        prior[i*192+j]=colors[(i%4==1)*3+j%3]^(i%4==2 && j==72);
    }
    memcpy(live,prior,sizeof(prior));
    stripe4(prior,NULL,full,NULL,NULL,0,FH4);
    for(int y=0;y<FH4;y+=16){
        int end=y+16>FH4?FH4:y+16;
        index15(&index_data,prior,y,end);
        stripe4(prior,NULL,side,NULL,NULL,y,end);
    }
    assert(!memcmp(side,full,sizeof(side)));
    assert(index_data.solid==NX4*FH4/2);
    compare();
    for(int byte=0;byte<192;byte++){
        for(int n=0;n<NT4;n+=7){
            int y=n/NX4*TH4+(byte%rows4(n/NX4*TH4));
            live[(y*NX4+n%NX4)*192+byte]^=1;
        }
        compare();
        memcpy(live,prior,sizeof(prior));
    }
    compare();
    puts("Exact compact comparison, hash collisions, 192 offsets and residual equivalence OK");
}
