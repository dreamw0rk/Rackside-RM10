// SPDX-License-Identifier: GPL-2.0
// This test has no camera handles. It only encodes two synthetic NV12
// charts from the test client. One length-prefixed IDR per chart.
#define VE_HEVC_MAX_KBPS 60000
#include "../nv12/stream/venc.c"
#include <sys/resource.h>
#include <unistd.h>
enum { WIDTH=2304, HEIGHT=1440, SIZE=WIDTH*HEIGHT*3/2 };
int main(void) {
    struct rlimit limit = {0,0};
    if (!getuid() || setrlimit(RLIMIT_CORE,&limit)) return 2;
    uint8_t *nv=malloc(SIZE), *out=malloc(SIZE);
    if(!nv || !out) return 3;
    for(int test=0;test<2;test++) {
        uint8_t cells[24][3];
        if (fread(cells,1,sizeof cells,stdin)!=sizeof cells) return 4;
        for(int i=0;i<24;i++) {
            int x=i%6*384,y=i/6*360;
            for(int j=0;j<360;j++) memset(nv+(y+j)*WIDTH+x,cells[i][0],384);
            for(int j=0;j<180;j++) {
                uint8_t *uv=nv+WIDTH*HEIGHT+(y/2+j)*WIDTH+x;
                for(int k=0;k<384;k+=2) {uv[k]=cells[i][1];uv[k+1]=cells[i][2];}
            }
        }
        Encoder *e=ve_create_parts(WIDTH,HEIGHT,265,60000,60,23);
        if(!e) return 5;
        int n=ve_frame(e,nv,SIZE,out,SIZE,1);
        if(n<6 || n>SIZE) return 6;
        if(fwrite(&n,sizeof n,1,stdout)!=1 || fwrite(out,1,n,stdout)!=(size_t)n) return 7;
        ve_free(e);
    }
    free(nv);
    free(out);
    return fflush(stdout)!=0;
}
