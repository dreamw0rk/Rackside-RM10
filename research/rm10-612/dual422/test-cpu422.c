// SPDX-License-Identifier: GPL-2.0
// Synthetic NV16 chroma only. Optional stdout is one grid SEI for the Mac test.
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include "../isp-size.h"
enum { W=RM10_WIDTH, H=RM10_HEIGHT };
#define RM10_MAIN_GEOMETRY
#include "residual.h"
static int64_t ns(void) {
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC,&t));
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
#include "cpu422.h"

static uint8_t prior[P],input[P],out[DETAIL_LIMIT],sei[SEI_LIMIT],decoded[DETAIL_LIMIT];
static uint8_t ref_packed[P/2],ref_u[W*AH/4],ref_v[W*AH/4];
static struct grid g;
static void check_pack_exact(void) {
    struct cpu422 *tmp=calloc(1,sizeof(*tmp));
    assert(tmp);
    uint32_t seed=0x13579bdfu;
    for(size_t i=0;i<P;i++) {
        seed=seed*1664525u+1013904223u;
        tmp->uv[i]=(uint8_t)(seed>>24);
    }
    for(int inv=0;inv<2;inv++) {
        memset(tmp->steady,0,sizeof(tmp->steady));
        for(int tr=0;tr<GRID_ROWS;tr++) {
            for(int tc=0;tc<GRID_COLS;tc++) {
                int on=((tr+tc)&1)^inv;
                grid_set(tmp->steady,(unsigned)(tr*GRID_COLS+tc),on);
            }
        }
        memset(tmp->aux_y,0x5a,sizeof(tmp->aux_y));
        memset(tmp->aux_u,0x5a,sizeof(tmp->aux_u));
        memset(tmp->aux_v,0x5a,sizeof(tmp->aux_v));
        cpu_pack_i420(tmp);
        split_uv(tmp->uv,NULL,ref_packed);
        grid_neutral(ref_packed,tmp->steady);
        const uint8_t *src=ref_packed+W*AH;
        for(unsigned i=0;i<W*AH/4;i+=16) {
            uint8x16x2_t pair=vld2q_u8(src+2*i);
            vst1q_u8(ref_u+i,pair.val[0]);
            vst1q_u8(ref_v+i,pair.val[1]);
        }
        assert(!memcmp(tmp->aux_y,ref_packed,sizeof(tmp->aux_y)));
        assert(!memcmp(tmp->aux_u,ref_u,sizeof(tmp->aux_u)));
        assert(!memcmp(tmp->aux_v,ref_v,sizeof(tmp->aux_v)));
    }
    free(tmp);
}
static void observe(void) {
    grid_observe(&g,prior,input,g.last+16683333,150000000);
}
static void ready(struct cpu422 *job) {
    int64_t until=ns()+3000000000LL;
    while(atomic_load(&job->state)==CPU_BUSY && ns()<until) usleep(500);
    assert(atomic_load(&job->state)==CPU_READY);
    fprintf(stderr,"cpu422 %dx%d bytes=%d encode_us=%lld\n",W,H,job->bytes,
            (long long)(job->finished-job->submitted)/1000);
}
int main(int argc,char **argv) {
    check_pack_exact();
    assert(!cpu_start(0) && !cpu_start(31));
    struct cpu422 *job=cpu_start(30);
    assert(job);
    for(int y=0;y<H;y++) for(int x=0;x<W;x++) {
        int sign=(y&1)?-1:1;
        input[y*W+x]=128+sign*((x&1)?-25:((x/128+y/96)%2 ? 42:22));
    }
    for(int i=0;i<12;i++) observe();
    assert(g.stable==GRID_COUNT && cpu_submit(job,&g,prior));
    assert(!cpu_submit(job,&g,prior));
    input[0]^=7; observe();
    input[0]^=7;
    for(int i=0;i<11;i++) observe();
    assert(g.stable==GRID_COUNT);
    ready(job);
    int n=cpu_accept(job,&g,out);
    assert(n>6 && n<=DETAIL_LIMIT && g.usable==GRID_COUNT-1 && !grid_has(g.valid,0));
    assert(!cpu_accept(job,&g,out));
    size_t len=grid_sei(sei,sizeof(sei),0x80000001,out,n,g.valid);
    uint32_t gen=0;
    uint8_t mask[GRID_BYTES];
    int partial=0;
    size_t bytes=0;
    assert(len && read_grid_geometry(sei+4,len-4,&gen,decoded,&bytes,mask,&partial,
                                   grid_version(W,H),GRID_COUNT));
    assert(partial && gen==0x80000001 && bytes==(size_t)n && !memcmp(decoded,out,n));
    assert(!memcmp(g.valid,mask,GRID_BYTES));
    if(argc==2 && !strcmp(argv[1],"sei")) assert(fwrite(sei,1,len,stdout)==len);
    assert(cpu_submit(job,&g,prior));
    observe();
    ready(job);
    assert(cpu_accept(job,&g,out)>6 && g.usable==GRID_COUNT);
    assert(cpu_submit(job,&g,prior));
    job->obsolete=1;
    observe();
    ready(job);
    assert(!cpu_accept(job,&g,out) && job->stale==1);
    assert(cpu_submit(job,&g,prior));
    g.last+=500000001;
    ready(job);
    assert(!cpu_accept(job,&g,out) && job->stale==2);
    // Even the coarser retry cannot fit a full plane of chroma noise.
    // Reject it without publishing a partial NAL, then accept a clean IDR.
    uint32_t noise=17;
    for(size_t i=0;i<sizeof(input);i++) {
        noise=noise*1664525u+1013904223u;
        input[i]=(uint8_t)(noise>>24);
    }
    for(int i=0;i<12;i++) observe();
    assert(!g.usable && g.stable==GRID_COUNT && cpu_submit(job,&g,prior));
    observe();
    ready(job);
    assert(!job->bytes && !cpu_accept(job,&g,out) && job->oversize==1 && !g.usable);
    memset(input,128,sizeof(input));
    for(int i=0;i<12;i++) observe();
    assert(cpu_submit(job,&g,prior));
    observe();
    ready(job);
    assert(cpu_accept(job,&g,out)>6 && g.usable==GRID_COUNT && job->accepted==3);
    assert(cpu_submit(job,&g,prior));
    cpu_stop(job);
    return 0;
}
