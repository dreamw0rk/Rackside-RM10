// SPDX-License-Identifier: GPL-2.0
// Use generated, constant-valued rectangles. No HDMI or live pixels.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/mman.h>
#include "tiles.h"
#include "rga-scale.h"
int main(void) {
    if(!getuid()) return 1;
    struct scaler s={0};
    int out=scale_open(&s),in=scale_alloc(SOURCE_SIZE);
    if(out<0 || in<0) return 2;
    uint8_t *a=mmap(NULL,SOURCE_SIZE,PROT_READ|PROT_WRITE,MAP_SHARED,in,0);
    uint8_t *b=mmap(NULL,PIX,PROT_READ,MAP_SHARED,out,0);
    if(a==MAP_FAILED || b==MAP_FAILED) return 3;
    if(scale_sync(in,DMA_BUF_SYNC_START|DMA_BUF_SYNC_WRITE)) return 4;
    for(int y=0;y<1440;y++) for(int x=0;x<2304;x++)
        a[y*2304+x]=20+((x/2/32+y/2/24)%6)*36;
    if(scale_sync(in,DMA_BUF_SYNC_END|DMA_BUF_SYNC_WRITE)) return 4;
    unsigned errors=0;
    for(int i=0;i<8;i++) {
        if(scale_luma(&s,-in-1,0,b,i)!=!i) return 5;
        for(int y=0;y<IN_H;y++) for(int x=0;x<IN_W;x++) {
            if(x%32==0 || x%32==31 || y%24==0 || y%24==23) continue;
            int v=20+((x/32+y/24)%6)*36;
            errors+=abs((int)s.last[y*IN_W+x]-v)>1;
        }
    }
    printf("RGA pixel_errors=%u\n",errors);
    munmap(a,SOURCE_SIZE);munmap(b,PIX);
    close(in);
    scale_close(&s);
    return errors?6:0;
}
