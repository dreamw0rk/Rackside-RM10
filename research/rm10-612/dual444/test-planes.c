// SPDX-License-Identifier: GPL-2.0
#include "tiles.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
static uint8_t frame[FP4*3], main4[FN4], side4[FN4], out[FP4*2];
static uint8_t net[SEI_LIMIT], payload[DETAIL_LIMIT], scratch[DETAIL_LIMIT];
int main(void){
    uint8_t mask[GRID_BYTES]={0},readmask[GRID_BYTES];
    size_t n=0;
    uint32_t gen=0;
    assert(!sei4(net,sizeof(net),1,NULL,0,mask));
    for(int i=0;i<NT4;i++) grid_set(mask,i,1);
    for(int i=0;i<DETAIL_LIMIT;i++) payload[i]=(i%3==2)?(i%5):0;
    for(size_t k=0;k<=DETAIL_LIMIT;k+=DETAIL_LIMIT){
        size_t m=sei4(net,sizeof(net),17,payload,k,mask);
        assert(m>0 && m<=sizeof(net));
        assert(read4(net+4,m-4,&gen,scratch,&n,readmask));
        assert(gen==17 && n==k && !memcmp(mask,readmask,GRID_BYTES) && !memcmp(scratch,payload,k));
        assert(!read_grid(net+4,m-4,&gen,scratch,&n,readmask,NULL));
        assert(!read4(net+4,m-5,&gen,scratch,&n,readmask));
    }
    size_t tag=sei4(net,sizeof(net),17,NULL,0,mask);
    assert(tag>GRID_BYTES);
    assert(budget4(net,sizeof(net),AU_BUDGET4-tag,17,NULL,0,mask)==tag);
    assert(budget4(net,sizeof(net),AU_BUDGET4-tag+1,17,NULL,0,mask)==tag);
    assert(budget4(net,sizeof(net),AU_BUDGET4+1,17,NULL,0,mask)==tag);
    assert(!budget4(net,tag-1,AU_BUDGET4+1,17,NULL,0,mask));
    assert(!budget4(net,sizeof(net),AU_BUDGET4+1,17,payload,1,mask));
    assert(!budget4(net,sizeof(net),AU_BUDGET4-2048,17,payload,2000,mask));
    size_t m=grid_sei(net,sizeof(net),17,payload,0,mask);
    assert(!read4(net+4,m-4,&gen,scratch,&n,readmask));
    mask[NM4-1]|=128;
    assert(!sei4(net,sizeof(net),17,NULL,0,mask));
    mask[NM4-1]&=15;
    for(size_t i=0;i<sizeof(frame);i++) frame[i]=(uint8_t)(rand()>>7);
    pack4(frame,main4,side4);
    assert(join4(main4+FP4,FW4,side4,FW4,side4+FP4,FW4,out,FW4*2,mask)==NT4);
    double se=0,ref=0;
    int max=0;
    for(int i=0;i<FP4;i++){
        int r=frame[3*i],g=frame[3*i+1],b=frame[3*i+2];
        assert(main4[i]==16+((47*r+157*g+16*b+128)>>8));
        for(int c=0;c<2;c++){
            int expected=128+((128+(c?112*r-102*g-10*b:-25*r-87*g+112*b))>>8);
            int e=abs(out[2*i+c]-expected);
            if(e>max)max=e;
            se+=e*e;
            int l=main4[FP4+(i/FW4/2)*FW4+((i%FW4)&~1)+c]-expected;
            ref+=l*l;
        }
    }
    assert(max<=2);
    static uint8_t second[FN4], test[FN4], dirty[NT4]={0};
    frame[3*(FP4-1)+1]^=128;
    for(int i=0;i<4;i++)stripe4(frame,test,second,side4,dirty,NY4*i/4*TH4,i==3?FH4:NY4*(i+1)/4*TH4);
    assert(matches4(second,side4,readmask)==NT4-1);
    for(int i=0;i<NT4;i++)assert(grid_has(readmask,i)==!dirty[i]);
    assert(dirty[NT4-1]);
    grid_set(mask,NT4-1,0);
    assert(join4(main4+FP4,FW4,side4,FW4,side4+FP4,FW4,out,FW4*2,mask)==NT4-1);
    for(int y=(NY4-1)*TH4;y<FH4;y++)for(int x=FW4-TW4;x<FW4;x++)for(int c=0;c<2;c++)
        assert(out[2*(y*FW4+x)+c]==main4[FP4+y/2*FW4+(x&~1)+c]);
    // DMA mode has no base destination. A second pass over the same
    // input must match all residuals, including the final, short tile.
    memset(dirty,0,sizeof(dirty));
    stripe4(frame,NULL,second,NULL,NULL,0,FH4);
    stripe4(frame,NULL,NULL,second,dirty,0,FH4);
    for(int i=0;i<NT4;i++)assert(!dirty[i]);
    for(int x=0;x<FW4;x+=2){
        int u[2];
        for(int j=0;j<2;j++){
            const uint8_t *s=frame+3*(x+j);
            u[j]=128+((128-26*s[0]-87*s[1]+112*s[2])>>8);
        }
        assert(second[x/2]==128+((u[0]-u[1])>>1));
    }
    frame[3*(FP4-1)]^=128;
    stripe4(frame,NULL,NULL,second,dirty,0,FH4);
    assert(dirty[NT4-1]);
    for(int i=0;i<NT4-1;i++)assert(!dirty[i]);
    printf("SEI v1/v2/v3 separation, max payload, bounds, random RGB, %d tiles, last edge OK. Before HEVC: chroma RMSE %.3f -> %.3f, max %d\n",NT4,sqrt(ref/(FP4*2)),sqrt(se/(FP4*2)),max);
}
