// SPDX-License-Identifier: GPL-2.0
// VEPU511 gate qualification with an independent synthetic DMA-BUF.
// Only test metadata and comparisons leave this process.
#define VE_HEVC_MAX_KBPS 60000
#define LAB_RATE 60000
#define LAB_GOP 60
#include "line-common.h"
#include "rm10-online.h"
#include <stdatomic.h>

static int gate;
static _Atomic int running;
static unsigned hold_us, peak, changes, active, reads, different;
static void *watch(void *opaque) {
    struct rm10_meter r;
    unsigned last = 0;
    MppBuffer dma=opaque;
    while (atomic_load(&running)) {
        CHECK(!ioctl(gate, RM10_METER, &r));
        if (r.finish)
            break;
        if (r.start) {
            unsigned lines = r.isp & 0x3fff;
            reads++;
            if (lines > peak) peak = lines;
            if (lines && lines != last) changes++;
            if (r.isp & (1U << 27)) active++;
            last = lines;
            for (int k = 0; k < 4; k++) {
                unsigned l = r.source[k] & 0x3fff;
                unsigned v = (r.source[k] >> 16) & 0x3fff;
                if (l || v) different++;
            }
            if (hold_us && ns() - (int64_t)r.start >= (int64_t)hold_us * 1000) {
                printf("hold %u %u %u %u %u %u %u %u %u %u\n",
                       r.isp,r.ctrl,r.buffers[0],r.buffers[1],r.buffers[2],r.buffers[3],
                       r.source[0],r.source[1],r.source[2],r.source[3]);
                // The lower half was intentionally wrong until this point.
                // A premature reader cannot match the complete reference.
                uint8_t *src=mpp_buffer_get_ptr(dma);
                CHECK(!mpp_buffer_sync_begin(dma));
                for(int i=0;i<W*64;i++) {
                    int j=W*768+i;
                    src[j]=(j/W*7+j%W/16*9+j/13) & 255;
                    j=UV+W*384+i;
                    src[j]=(j/W*7+j%W/16*9+j/13) & 255;
                }
                CHECK(!mpp_buffer_sync_end(dma));
                if (ioctl(gate, RM10_ADVANCE)) CHECK(errno == EPROTO);
                break;
            }
        }
        usleep(140);
    }
    return NULL;
}
static int encode(Encoder *e, MppBuffer in, uint8_t *out) {
    int imported = 0;
    int n = ve_frame_dma(e,NULL,FULL,out,FULL,1,mpp_buffer_get_fd(in),&imported);
    CHECK(n>0 && imported);
    return n;
}
int main(int argc,char **argv) {
    struct rlimit limit={0,0};
    struct utsname os;
    CHECK(argc==5 && getuid()!=0 && !setrlimit(RLIMIT_CORE,&limit));
    CHECK(!uname(&os) && !strcmp(os.release,"6.12.69-rm10-slice1"));
    gate=number(argv[1]);
    int path=number(argv[2]);
    unsigned variant=number(argv[3]);
    hold_us=number(argv[4])*1000;
    CHECK(gate>2 && (path==RM10_PASSIVE || path==RM10_OBSERVE || path==RM10_TEST));
    CHECK(variant<=3 && (path==RM10_TEST ? hold_us>=16000 && hold_us<=26000 : !hold_us));
    setvbuf(stdout,NULL,_IOLBF,0);
    Encoder *a=ve_create(W,H,265,LAB_RATE,60), *b=ve_create(W,H,265,LAB_RATE,60);
    MppBuffer in=NULL;
    uint8_t *first=malloc(FULL), *second=malloc(FULL);
    CHECK(a && b && first && second && !mpp_buffer_get(a->group,&in,FULL));
    uint8_t *src=mpp_buffer_get_ptr(in);
    CHECK(src && !mpp_buffer_sync_begin(in));
    for(int i=0;i<FULL;i++) src[i]=(i/W*7+i%W/16*9+(i/W>480 ? i/13 : 0)) & 255;
    CHECK(!mpp_buffer_sync_end(in));
    int ref=encode(a,in,first);
    if (hold_us) {
        CHECK(!mpp_buffer_sync_begin(in));
        memset(src+W*768,0,W*64);
        memset(src+UV+W*384,255,W*64);
        CHECK(!mpp_buffer_sync_end(in));
    }
    CHECK(!ioctl(gate,RM10_VARIANT,&variant));
    struct rm10_online q={.fd=mpp_buffer_get_fd(in),.fence=-1,.path=path};
    CHECK(!ioctl(gate,RM10_BIND,&q));
    pthread_t t;
    running=1;
    CHECK(!pthread_create(&t,NULL,watch,in));
    int n=encode(b,in,second);
    running=0;
    CHECK(!pthread_join(t,NULL));
    struct rm10_meter r;
    CHECK(!ioctl(gate,RM10_END,&r));
    int same=ref==n && !memcmp(first,second,n);
    printf("proof %d %u %u %u %u %u %llu %llu %llu %u %u %u %u %u %u %d\n",
           path,variant,r.starts,r.held,r.irq,r.errors,
           (unsigned long long)r.start,(unsigned long long)r.unblock,(unsigned long long)r.finish,
           peak,changes,active,reads,different,r.sampled,same);
    CHECK(r.starts==1 && r.finish>r.start && (r.irq&1) && !r.errors && same);
    if(path==RM10_TEST)
        CHECK(r.held && r.unblock>=r.start+(uint64_t)hold_us*1000 && r.finish>r.unblock);
    mpp_buffer_put(in);
    ve_free(a); ve_free(b); free(first); free(second);
    return 0;
}
