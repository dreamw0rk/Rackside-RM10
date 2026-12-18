// SPDX-License-Identifier: GPL-2.0
// This program does not open a capture device.
#define _GNU_SOURCE
#include "../planes.h"
#include "client.h"
#include <math.h>
#include <sys/resource.h>
static uint8_t original[FN4],npu[FN4],prior[FN4],dirty[NT4];
static uint32_t seed=154;
static uint8_t noise(void){
    seed=seed*1664525u+1013904223u;
    return seed>>24;
}
#define REQUIRE14(c) do{if(!(c)){fprintf(stderr,"fixture failed at %d errno=%d\n",__LINE__,errno);return 2;}}while(0)
int main(void){
    struct rlimit zero={0,0};
    REQUIRE14(getuid()!=0 && !setrlimit(RLIMIT_CORE,&zero));
    int fd=alloc14("/dev/dma_heap/system");
    REQUIRE14(fd>=0);
    uint8_t *src=mmap(NULL,INPUT14,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    REQUIRE14(src!=MAP_FAILED);
    int result=0;
    for(unsigned j=0;j<12;j++){
        struct dma_buf_sync op={.flags=DMA_BUF_SYNC_START|DMA_BUF_SYNC_RW};
        REQUIRE14(!ioctl(fd,DMA_BUF_IOCTL_SYNC,&op));
        if(j==0)memset(src,128,INPUT14);
        if(j==1)for(int i=0;i<INPUT14;i++)src[i]=noise();
        if(j==2)for(int i=0;i<FP4;i++)for(int k=0;k<3;k++)
            src[3*i+k]=255*((i*1031+i/FW4*1559)>>(k*3+2)&1);
        if(j==3)for(int i=0;i<FP4;i++){
            int x=i%FW4,y=i/FW4;
            int on=((y%24<2 || x%13==1 || x%13==11) && (x/48+y/32)%3!=0);
            for(int k=0;k<3;k++)src[3*i+k]=on?((k+x/128+y/120)%3==0?248:18):242;
        }
        if(j==4)src[INPUT14-1]^=255;
        stripe4(src,NULL,original,NULL,NULL,0,FH4);
        op.flags=DMA_BUF_SYNC_END|DMA_BUF_SYNC_RW;
        REQUIRE14(!ioctl(fd,DMA_BUF_IOCTL_SYNC,&op));
        uint64_t t=us14();
        REQUIRE14(submit14(fd));
        uint64_t post=us14();
        memset(dirty,0,sizeof(dirty));
        arrange14(npu,j?prior:NULL,dirty,0,FH4);
        uint64_t end=us14();
        long long ss=0;unsigned maximum=0,changes=0;
        for(int i=0;i<FN4;i++){
            unsigned e=abs((int)original[i]-npu[i]);
            if(e>maximum)maximum=e;
            ss+=e*e;
        }
        for(int i=0;i<NT4;i++)changes+=dirty[i]!=0;
        printf("pattern=%u max=%u rmse=%.4f dirty=%u rga=%u run=%u export=%u ipc_total=%llu post=%llu\n",
               j,maximum,sqrt((double)ss/FN4),changes,np14.meta.rga,np14.meta.run,np14.meta.export_us,
               (unsigned long long)(post-t),(unsigned long long)(end-post));fflush(stdout);
        if(maximum>3 || ss>FN4 || (j==0 && maximum) || (j==4 && (changes!=1 || !dirty[NT4-1])) ||
           (j>4 && changes))result=7;
        memcpy(prior,npu,sizeof(prior));
    }
    close14();munmap(src,INPUT14);close(fd);
    return result;
}
