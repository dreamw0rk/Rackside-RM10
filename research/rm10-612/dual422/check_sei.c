// SPDX-License-Identifier: GPL-2.0
#include "extension.h"
#include <assert.h>
static uint8_t src[DETAIL_LIMIT],wire[SEI_LIMIT],out[DETAIL_LIMIT];
int main(void) {
    size_t count[]={0,1,2,3,4,234,235,236,490,8192,DETAIL_LIMIT};
    for(int k=0;k<3;k++) {
        for(unsigned j=0;j<DETAIL_LIMIT;j++) src[j]=k==0?0:k==1?j%5:(uint8_t)(j*133);
        for(size_t i=0;i<sizeof(count)/sizeof(*count);i++){
            uint32_t g=0;
            size_t n=count[i],m=detail_sei(wire,SEI_LIMIT,1,src,n),s=0;
            assert(m && read_detail(wire+4,m-4,&g,out,&s) && s==n && g==1 && !memcmp(src,out,n));
            for(size_t j=5;j<m;j++) assert(wire[j]>2 || wire[j-1] || wire[j-2]);
            assert(!read_detail(wire+4,m-5,&g,out,&s));
            wire[m-1]=0;
            assert(!read_detail(wire+4,m-4,&g,out,&s));
            assert(!detail_sei(wire,m-1,1,src,n));
        }
    }
    assert(!detail_sei(wire,SEI_LIMIT,1,src,DETAIL_LIMIT+1));
    return 0;
}
