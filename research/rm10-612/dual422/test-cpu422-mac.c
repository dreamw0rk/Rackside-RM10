// SPDX-License-Identifier: GPL-2.0
// Read the synthetic SEI produced by test-cpu422.c, using Prizma's VT decoder.
#include <assert.h>
#include <stdio.h>
#define RM10_DYNAMIC_422
#define RM10_METAL_ADAPTER
#include "vt422.h"
#include "extension.h"
static Decoder dec;
static uint8_t sei[SEI_LIMIT],hevc[DETAIL_LIMIT],mask[304];

int main(int argc,char **argv) {
    assert(argc==3);
    int w=atoi(argv[1]),h=atoi(argv[2]);
    unsigned count=(w+63)/64*((h+31)/32);
    assert(grid_version(w,h) && count<=2430);
    size_t n=fread(sei,1,sizeof(sei),stdin),bytes=0;
    int partial=0;
    uint32_t gen=0;
    assert(n>4 && read_grid_geometry(sei+4,n-4,&gen,hevc,&bytes,mask,&partial,
                                     grid_version(w,h),count));
    assert(partial && gen==0x80000001 && !grid_has(mask,0) && grid_has(mask,count-1));
    dec.width=w;
    dec.height=h/3;
    int rc=decode(&dec,hevc,(int)bytes);
    if(rc) { fprintf(stderr,"VT error %d\n",rc); return 1; }
    assert(!CVPixelBufferLockBaseAddress(dec.pic,kCVPixelBufferLock_ReadOnly));
    uint8_t *y=ADDR(dec.pic,0),*uv=ADDR(dec.pic,1);
    assert(abs(y[4]-150)<5 && abs(y[w/2+4]-103)<5);
    assert(abs(uv[0]-((h/3*2/96)%2 ? 170:150))<5 && abs(uv[1]-103)<5);
    CVPixelBufferUnlockBaseAddress(dec.pic,kCVPixelBufferLock_ReadOnly);
    release_decoder(&dec);
    printf("Prizma hardware decode and residual planes OK %dx%d\n",w,h);
    return 0;
}
