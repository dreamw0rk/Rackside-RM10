// SPDX-License-Identifier: GPL-2.0
#pragma once
#include "wire.h"
// A tile's correction depends only on six packed residual samples per 2x2.
// No prediction from luma, previous picture, block hashes or timestamps.
static inline int equal4(const uint8_t *a,const uint8_t *b,int t){
    int top=(t/NX4)*TH4,x=(t%NX4)*TW4,rows=rows4(top);
    for(int y=top;y<top+rows;y++){
        int h=y*FW4+x/2;
        if(memcmp(a+h,b+h,TW4/2) || memcmp(a+h+FW4/2,b+h+FW4/2,TW4/2))return 0;
        if(!(y&1)){
            int v=FP4+y/2*FW4+x;
            if(memcmp(a+v,b+v,TW4))return 0;
        }
    }
    return 1;
}
static inline unsigned matches4(const uint8_t *a,const uint8_t *b,uint8_t *mask){
    memset(mask,0,GRID_BYTES);
    unsigned n=0;
    for(int i=0;i<NT4;i++)if(equal4(a,b,i)){
        grid_set(mask,i,1);
        n++;
    }
    return n;
}
