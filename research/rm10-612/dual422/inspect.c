// SPDX-License-Identifier: GPL-2.0
// Read only aggregate counts and timestamps from the secondary path.
#include "residual.h"
#include "selfpath.h"
#include <time.h>
#include <stdlib.h>
#include <sys/resource.h>
int main(void) {
    struct rlimit r={0,0};
    if(!getuid() || setrlimit(RLIMIT_CORE,&r)) return 1;
    struct side_cam cam;
    if(side_open(&cam)) return 2;
    int i;
    for(i=0;i<300;i++) {
        struct pollfd p={.fd=cam.fd,.events=POLLIN};
        struct v4l2_buffer b;
        if(poll(&p,1,750)!=1 || side_next(&cam,&b)!=1) break;
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC,&t);
        unsigned different=0,valid=0;
        if(!(i%15)){
            const uint8_t *uv=cam.ptr[b.index]+P;
            for(int row=0;row<H;row+=4) for(int x=0;x<W;x+=16) {
                int j=row*W+x;
                different+=abs(uv[j]-uv[j+W])>3;
                valid+=uv[j]>8 && uv[j]<248;
            }
        }
        if(side_queue(&cam,b.index)) break;
        printf("%u %lld %lld %u %u\n",b.sequence,
          (long long)b.timestamp.tv_sec*1000000+b.timestamp.tv_usec,
          (long long)t.tv_sec*1000000+t.tv_nsec/1000,different,valid);
    }
    side_close(&cam);
    return i==300?0:3;
}
