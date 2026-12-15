// SPDX-License-Identifier: GPL-2.0
// Linux AArch64. No NPU, camera, or encoder required.
#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
typedef struct { int x,y,w,h,quality; } MppEncROIRegion;
typedef struct { unsigned number; MppEncROIRegion *regions; } MppEncROICfg;
typedef struct { MppEncROICfg roi; } Encoder;
#include "client.h"

static uint8_t full[PIX*4];
int main(void) {
    struct text_client c;
    text_start(&c);  // No broker in the test container.
    assert(c.fd<0);
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK,0,pair));
    c.fd=pair[0];
    c.pixels=mmap(NULL,PIX,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(c.pixels!=MAP_FAILED);
    for(unsigned i=0;i<sizeof(full);i++) full[i]=(uint8_t)(i*97+i/13);
    int64_t t=1000000000,step=100000000,stamp;
    text_tick(&c,t,full);
    for(int y=0;y<IN_H;y++) for(int x=0;x<IN_W;x++) {
        uint8_t *p=full+4*y*IN_W+2*x;
        assert(c.pixels[y*IN_W+x]==(p[0]+p[1]+p[2*IN_W]+p[2*IN_W+1]+2)/4);
    }
    assert(c.busy && recv(pair[1],&stamp,8,0)==8 && stamp==t);
    text_tick(&c,t+step,full);
    assert(c.busy && recv(pair[1],&stamp,8,0)<0 && errno==EAGAIN);
    struct text_map m={.sof=t,.count=1,.infer_us=42,.box={{0,0,128,64}}};
    assert(send(pair[1],&m,sizeof(m),0)==sizeof(m));
    for(int i=1;i<=9;i++) {
        text_tick(&c,t+i*step,full);
        assert(!c.busy && c.map.sof==t+i*step && !c.map.infer_us);
    }
    Encoder e;
    MppEncROIRegion r[MAX_BOX];
    assert(text_install(&e,r,&c.map,c.map.sof,-6)==1 && e.roi.regions[0].quality==-6);
    assert(!text_install(&e,r,&c.map,c.map.sof+220000001,-6) && !e.roi.number);
    assert(!text_install(&e,r,&c.map,c.map.sof,1));
    t+=10*step;
    text_tick(&c,t,full);
    assert(c.busy && recv(pair[1],&stamp,8,0)==8 && stamp==t);
    m.sof=t;
    assert(send(pair[1],&m,sizeof(m),0)==sizeof(m));
    full[sizeof(full)-1]^=128;
    text_tick(&c,t+step,full);
    assert(c.busy && recv(pair[1],&stamp,8,0)==8 && stamp==t+step);
    text_tick(&c,t+step+2000000001LL,full);
    assert(c.fd<0 && !c.map.count && !c.pixels);
    close(pair[1]);
    return 0;
}
