// SPDX-License-Identifier: GPL-2.0
// VEPU511 gate qualification with an independent synthetic DMA-BUF.
// Only test metadata and comparisons leave this process.
#define VE_HEVC_MAX_KBPS 60000
#define LAB_RATE 60000
#define LAB_GOP 60
#include "line-common.h"
#include "rm10-ids.h"
#include <stdatomic.h>
#include <sys/prctl.h>

static int gate, phase;
static unsigned marker, marker_done, lead;
// The ungated 1920-wide negative control can finish before line 608.
// Move both the repair deadline and the poisoned band earlier together.
enum { POISON = W==1920 ? 448 : 768 };
static unsigned char valid_y[W*64], valid_uv[W*64];
static uint64_t marker_ns;

// Start a private synthetic job near the physical ISP frame boundary.
// No software line, ACK, or release is written in these tests.
static unsigned sof(int fd) {
    char text[32] = {0};
    CHECK(pread(fd,text,sizeof(text)-1,0)>0);
    return (unsigned)strtoul(text,NULL,10);
}
static void align_sof(void) {
    int fd=open("/sys/module/video_rkisp/parameters/rm10_start",O_RDONLY|O_CLOEXEC);
    CHECK(fd>=0);
    // FE reports the last completed ISP frame. Select the period just
    // before the 8-bit ID wraps to zero, the ENC_ID default.
    if (lead==1) {
        int id=open("/sys/module/video_rkisp/parameters/rm10_enc_id",O_RDONLY|O_CLOEXEC);
        CHECK(id>=0);
        int64_t limit=ns()+4800000000LL;
        while (sof(id)!=255) {
            CHECK(ns()<limit);
            usleep(350);
        }
        close(id);
        lead=12500;
    }
    unsigned before=sof(fd);
    int64_t expiry=ns()+100000000;
    do {
        CHECK(ns()<expiry);
        usleep(45);
    } while (sof(fd)==before);
    close(fd);
    if (lead)
        usleep(lead);
}
static _Atomic int running;
static unsigned seen, flips, ctrl, first_isp, last_isp;
// Keep trace I/O outside the measured interval. No pixels or DMA addresses.
struct sample { uint64_t elapsed; unsigned isp, ctrl, buf[4], src[4], pos[4]; };
static struct sample trace[1024];
static unsigned ntrace;
static int ids_test;
static unsigned hold_us, peak, changes, active, reads, different;
static void *watch(void *opaque) {
    struct rm10_meter r;
    unsigned last = 0;
    // Only the short synthetic observer needs fine wakeups. Default
    // timer slack can merge adjacent progress reads during boot.
    if (ids_test) CHECK(!prctl(PR_SET_TIMERSLACK, 1000UL, 0UL, 0UL, 0UL));
    MppBuffer dma=opaque;
    while (atomic_load(&running)) {
        struct rm10_progress progress={0};
        if (ids_test) {
            CHECK(!ioctl(gate, RM10_PROGRESS, &progress));
            r=progress.meter;
        } else {
            CHECK(!ioctl(gate, RM10_METER, &r));
        }
        if (r.finish)
            break;
        if (r.start) {
            if (ids_test && ntrace < sizeof(trace)/sizeof(trace[0])) {
                struct sample *p=&trace[ntrace++];
                p->elapsed=ns()-r.start;
                p->pos[0]=progress.vsp0;
                p->pos[1]=progress.vsp1;
                p->pos[2]=progress.vsp2;
                p->pos[3]=progress.entropy;
                p->isp=r.isp;
                p->ctrl=r.ctrl;
                memcpy(p->buf,r.buffers,sizeof(p->buf));
                memcpy(p->src,r.source,sizeof(p->src));
            }
            unsigned lines = r.isp & 0x3fff;
            if (!reads) first_isp = r.isp;
            flips |= first_isp ^ r.isp;
            seen |= r.isp;
            ctrl |= r.ctrl;
            last_isp = r.isp;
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
            int stamp = phase && !marker && lines >= (unsigned)phase && lines <= 1100;
            if (stamp || (hold_us && ns() - (int64_t)r.start >= (int64_t)hold_us * 1000)) {
                printf("hold %u %u %u %u %u %u %u %u %u %u\n",
                       r.isp,r.ctrl,r.buffers[0],r.buffers[1],r.buffers[2],r.buffers[3],
                       r.source[0],r.source[1],r.source[2],r.source[3]);
                // The lower half was intentionally wrong until this point.
                // A premature reader cannot match the complete reference.
                uint8_t *src=mpp_buffer_get_ptr(dma);
                CHECK(!mpp_buffer_sync_begin(dma));
                if (phase) {
                    memcpy(src + W*POISON, valid_y, sizeof(valid_y));
                    memcpy(src + UV + W*(POISON/2), valid_uv, sizeof(valid_uv));
                } else {
                    for(int i=0;i<W*64;i++) {
                        int j=W*POISON+i;
                        src[j]=(j/W*7+j%W/16*9+j/13) & 255;
                        j=UV+W*(POISON/2)+i;
                        src[j]=(j/W*7+j%W/16*9+j/13) & 255;
                    }
                }
                CHECK(!mpp_buffer_sync_end(dma));
                if (phase) {
                    marker=r.isp;
                    CHECK(!ioctl(gate, RM10_METER, &r));
                    marker_done=r.isp;
                    marker_ns=ns();
                } else {
                    if (ioctl(gate, RM10_ADVANCE)) CHECK(errno == EPROTO);
                    break;
                }
            }
        }
        usleep(ids_test ? 42 : (phase ? 55 : 140));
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
    CHECK((argc>=5 && argc<=7) && getuid()!=0 && !setrlimit(RLIMIT_CORE,&limit));
    CHECK(!uname(&os) && !strcmp(os.release,"6.12.69-rm10-slice1"));
    gate=number(argv[1]);
    int path=number(argv[2]);
    unsigned variant=number(argv[3]);
    hold_us=number(argv[4])*1000;
    CHECK(gate>2 && (path==RM10_PASSIVE || path==RM10_OBSERVE || path==RM10_TEST));
    ids_test=variant>=4;
    CHECK(!ids_test || (path==RM10_OBSERVE && argc==6));
    CHECK(variant<=68 && (path==RM10_TEST ? hold_us>=16000 && hold_us<=26000 : !hold_us));
    if (argc>=6) {
        if (argc==7) {
            char *end;
            long delay=strtol(argv[6],&end,10);
            CHECK(*argv[6] && !*end && delay>=0 && delay<=15500);
            lead=(unsigned)delay;
        }
        CHECK(lead==0 || lead==1 || (lead>=12500 && lead<=15500));
        phase=number(argv[5]);
        CHECK((path==RM10_OBSERVE || path==RM10_PASSIVE) &&
              (phase==64 || phase==POISON-160 || phase==POISON-128));
    }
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
    if (hold_us || phase) {
        CHECK(!mpp_buffer_sync_begin(in));
        if (phase) {
            memcpy(valid_y, src + W*POISON, sizeof(valid_y));
            memcpy(valid_uv, src + UV + W*(POISON/2), sizeof(valid_uv));
        }
        memset(src+W*POISON,0,W*64);
        memset(src+UV+W*(POISON/2),255,W*64);
        CHECK(!mpp_buffer_sync_end(in));
    }
    if (variant==27 || variant==68) {
        // Prepare the synthetic job during an active ISP frame. An attach
        // at frame turnover can leave a stale FIFO entry (CTRL 0x711,
        // ST_ENC bit 20). The kernel still waits for a fresh producer ID
        // and enforces its original launch window. No live-stream delay.
        lead=6000;
        align_sof();
    }
    CHECK(!ioctl(gate,RM10_VARIANT,&variant));
    struct rm10_online q={.fd=mpp_buffer_get_fd(in),.fence=-1,.path=path};
    CHECK(!ioctl(gate,RM10_BIND,&q));
    pthread_t t;
    running=1;
    CHECK(!pthread_create(&t,NULL,watch,in));
    if (phase && !ids_test) align_sof();
    int n=encode(b,in,second);
    running=0;
    CHECK(!pthread_join(t,NULL));
    struct rm10_meter r;
    if (ids_test) {
        struct rm10_ids z;
        CHECK(!ioctl(gate,RM10_IDS,&z));
        printf("ids %u %u %u %u %u %u %u %u %u %u %u\n",
               z.armed,z.isp,z.slot,z.ctrl,z.wanted,z.actual,z.cfg,z.wm,
               z.final_id,z.final_cfg,z.final_wm);
        for(unsigned i=0; i<ntrace; i++) {
            const struct sample *p=&trace[i];
            printf("sample %" PRIu64 " %u %u",p->elapsed,p->isp,p->ctrl);
            for(int k=0; k<4; k++) printf(" %u %u",p->buf[k],p->src[k]);
            printf(" %u %u %u %u\n",p->pos[0],p->pos[1],p->pos[2],p->pos[3]);
        }
    }
    CHECK(!ioctl(gate,RM10_END,&r));
    int same=ref==n && !memcmp(first,second,n);
    if (path == RM10_OBSERVE || path == RM10_PASSIVE)
        printf("input %u %u %u %u %u\n", first_isp, last_isp, seen, flips, ctrl);
    printf("proof %d %u %u %u %u %u %llu %llu %llu %u %u %u %u %u %u %d\n",
           path,variant,r.starts,r.held,r.irq,r.errors,
           (unsigned long long)r.start,(unsigned long long)r.unblock,(unsigned long long)r.finish,
           peak,changes,active,reads,different,r.sampled,same);
    if (phase) {
        printf("marker %d %u %u %llu\n", phase,marker,marker_done,
               (unsigned long long)marker_ns);
        CHECK(marker && marker_ns>r.start && r.finish>marker_ns);
    }
    CHECK(r.starts==1 && r.finish>r.start && (r.irq&1) && !r.errors && (same || phase));
    if(path==RM10_TEST)
        CHECK(r.held && r.unblock>=r.start+(uint64_t)hold_us*1000 && r.finish>r.unblock);
    mpp_buffer_put(in);
    ve_free(a); ve_free(b); free(first); free(second);
    return 0;
}
