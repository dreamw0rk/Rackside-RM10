// SPDX-License-Identifier: GPL-2.0
// Standalone RC2 test. Read only centers of a stationary 6 x 4 SDR chart.
// This is a rolling DMA buffer. Reject unstable samples and unknown content.
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>
#define W 2304
#define H 1440
#include "isp-wrap.h"

static int measure(const uint8_t *p, uint8_t out[72]) {
    static const int grey[] = {0,255,32,224,96,160,8,16,64,128,235,247};
    for (int i=0; i<24; i++) {
        const int x=(i%6)*384+176, y=(i/6)*360+164;
        unsigned l=0, u=0, v=0;
        for (int j=0; j<32; j++) {
            const uint8_t *line=p+W*(y+j)+x;
            for (int k=0; k<32; k++) l+=line[k];
        }
        for (int j=0; j<16; j++) {
            const uint8_t *line=p+W*(H+y/2+j)+x;
            for (int k=0; k<32; k+=2) {u+=line[k]; v+=line[k+1];}
        }
        out[3*i]=(l+512)/1024;
        out[3*i+1]=(u+128)/256;
        out[3*i+2]=(v+128)/256;
        if (i<12 && (abs(out[3*i]-grey[i])>42 ||
            abs(out[3*i+1]-128)>10 || abs(out[3*i+2]-128)>10)) return 0;
    }
    // Red, green, blue, cyan, magenta and yellow in order.
    return out[38]>182 && out[40]<100 && out[41]<100 && out[43]>182 &&
           out[47]<74 && out[49]>156 && out[50]>156 && out[52]<74;
}

int main(int argc, char **argv) {
    struct utsname os;
    struct rlimit limit={0,0};
    if (argc!=2 || !getuid() || setrlimit(RLIMIT_CORE,&limit) ||
        uname(&os) || strcmp(os.release,"6.12.69-rm10-slice1")) return 2;
    int dma, fd=start_wrap(argv[1],&dma);
    size_t n=W*H*3/2;
    uint8_t *p=mmap(NULL,n,PROT_READ,MAP_SHARED,dma,0);
    int ok=p!=MAP_FAILED;
    uint8_t samples[3][72]={0};
    usleep(450000);
    for (int i=0; i<3 && ok; i++) {
        struct dma_buf_sync sync={.flags=DMA_BUF_SYNC_READ | DMA_BUF_SYNC_START};
        usleep(70000);
        if (ioctl(dma,DMA_BUF_IOCTL_SYNC,&sync)) { ok=0; break; }
        ok=measure(p,samples[i]);
        sync.flags=DMA_BUF_SYNC_READ | DMA_BUF_SYNC_END;
        if (ioctl(dma,DMA_BUF_IOCTL_SYNC,&sync)) ok=0;
    }
    if (p!=MAP_FAILED) munmap(p,n);
    close(dma);
    stop_wrap(fd);
    if (!ok) return 9;
    uint8_t means[72];
    for (int i=0; i<72; i++) {
        int a=samples[0][i], b=samples[1][i], c=samples[2][i];
        if (abs(a-b)>5 || abs(a-c)>5 || abs(b-c)>5) return 10;
        means[i]=(a+b+c+1)/3;
    }
    return fwrite(means,1,72,stdout)!=72 || fflush(stdout)!=0;
}
