// SPDX-License-Identifier: GPL-2.0
// Single in-flight CPU job. Only the selfpath reader touches the live grid.
// No V4L2 buffer or MPP handle crosses the thread boundary.
#pragma once
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <x265.h>
#include "blocks.h"

enum cpu_state { CPU_IDLE, CPU_BUSY, CPU_READY, CPU_FAILED };
enum { CPU_MAX_AGE_NS=500000000 };
struct cpu422 {
    pthread_t thread;
    sem_t start;
    atomic_int state, stop;
    unsigned detail;
    int64_t sof, submitted, finished;
    uint8_t steady[GRID_BYTES];
    int obsolete; // reader only, set on a source discontinuity
    uint8_t uv[P], aux_y[W*AH], aux_u[W*AH/4], aux_v[W*AH/4];
    uint8_t data[DETAIL_LIMIT];
    int bytes;
    unsigned accepted, stale, oversize;
};

static x265_encoder *cpu_open(unsigned detail) {
    x265_param p;
    if(x265_param_default_preset(&p,"ultrafast","zerolatency")) return NULL;
    p.logLevel=X265_LOG_NONE;
    p.sourceWidth=W;
    p.sourceHeight=AH;
    p.internalCsp=X265_CSP_I420;
    p.fpsNum=2;
    p.fpsDenom=1;
    p.frameNumThreads=1;
    p.numaPools="none";
    p.bEnableWavefront=0;
    p.maxCUSize=32;
    p.minCUSize=32;
    p.psyRd=0;
    p.bEnableLoopFilter=0;
    p.bframes=0;
    p.lookaheadDepth=0;
    p.keyframeMax=1;
    p.bOpenGOP=0;
    p.bRepeatHeaders=1;
    p.bAnnexB=1;
    p.bEmitInfoSEI=0;
    p.rc.rateControlMode=X265_RC_CQP;
    // The setting is a quality hint. Bound each independent IDR separately.
    p.rc.qp=32-(int)(detail-5)*3/5;
    if(x265_param_apply_profile(&p,"main")) return NULL;
    return x265_encoder_open(&p);
}

static void cpu_pack_i420(struct cpu422 *job) {
    _Static_assert((W*AH)%4==0 && W%16==0 && H%6==0,"cpu422 i420 geometry");
    const uint8x16_t sign=vdupq_n_u8(128);
    for(int y=0;y<H/2;y++) {
        int tr=y/(GRID_Y/2);
        const uint8_t *row_uv=job->uv+(size_t)2*y*W;
        uint8_t *row_cb,*row_cr;
        if(y<AH) {
            row_cb=job->aux_y+(size_t)y*W;
            row_cr=row_cb+W/2;
        } else {
            size_t off=(size_t)(y-AH)*(W/2);
            row_cb=job->aux_u+off;
            row_cr=job->aux_v+off;
        }
        for(int tc=0;tc<GRID_COLS;tc++) {
            int tile_x=tc*GRID_X;
            int span=grid_span(W-tile_x,GRID_X);
            uint8_t *dst_cb=row_cb+tile_x/2;
            uint8_t *dst_cr=row_cr+tile_x/2;
            if(!grid_has(job->steady,(unsigned)(tr*GRID_COLS+tc))) {
                memset(dst_cb,128,(size_t)span/2);
                memset(dst_cr,128,(size_t)span/2);
                continue;
            }
            const uint8_t *s=row_uv+tile_x;
            int off=0;
            for(;off+32<=span;off+=32) {
                uint8x16_t t=vld1q_u8(s+off);
                uint8x16_t b=vld1q_u8(s+W+off);
                uint8x16_t u=vld1q_u8(s+off+16);
                uint8x16_t v=vld1q_u8(s+W+off+16);
                uint8x16_t d=veorq_u8(vhsubq_u8(t,b),sign);
                uint8x16_t e=veorq_u8(vhsubq_u8(u,v),sign);
                vst1q_u8(dst_cb+off/2,vuzp1q_u8(d,e));
                vst1q_u8(dst_cr+off/2,vuzp2q_u8(d,e));
            }
            if(span&16) {
                off=span-16;
                uint8x16_t t=vld1q_u8(s+off);
                uint8x16_t b=vld1q_u8(s+W+off);
                uint8x16_t d=veorq_u8(vhsubq_u8(t,b),sign);
                vst1_u8(dst_cb+off/2,vget_low_u8(vuzp1q_u8(d,d)));
                vst1_u8(dst_cr+off/2,vget_low_u8(vuzp2q_u8(d,d)));
            }
        }
    }
}

static int cpu_encode(struct cpu422 *job,x265_encoder *enc,x265_param *param) {
    cpu_pack_i420(job);
    x265_picture pic;
    x265_picture_init(param,&pic);
    pic.planes[0]=job->aux_y;
    pic.planes[1]=job->aux_u;
    pic.planes[2]=job->aux_v;
    pic.stride[0]=W;
    pic.stride[1]=pic.stride[2]=W/2;
    pic.sliceType=X265_TYPE_IDR;
    for(int pass=0;pass<2;pass++) {
        // Do not spend a second encode on an already expired update.
        if(pass && ns()-job->submitted>=CPU_MAX_AGE_NS) return 0;
        pic.pts=job->sof+pass;
        pic.forceqp=1+param->rc.qp+pass*12;
        x265_nal *nals=NULL;
        uint32_t count=0;
        if(x265_encoder_encode(enc,&nals,&count,&pic,NULL)!=1) return -1;
        size_t n=0;
        for(uint32_t i=0;i<count;i++) {
            size_t bytes=nals[i].sizeBytes;
            if(bytes>sizeof(job->data)-n) { n=0; break; }
            memcpy(job->data+n,nals[i].payload,bytes);
            n+=bytes;
        }
        if(n>=6) return (int)n;
    }
    return 0;
}

static void *cpu_run(void *opaque) {
    struct cpu422 *job=opaque;
    x265_encoder *enc=cpu_open(job->detail);
    if(!enc) { atomic_store(&job->state,CPU_FAILED); return NULL; }
    x265_param param;
    x265_encoder_parameters(enc,&param);
    for(;;) {
        int rc;
        do rc=sem_wait(&job->start); while(rc && errno==EINTR);
        if(rc || atomic_load(&job->stop)) break;
        job->submitted=ns();
        job->bytes=cpu_encode(job,enc,&param);
        job->finished=ns();
        if(job->bytes<0) break;
        atomic_store(&job->state,CPU_READY);
    }
    atomic_store(&job->state,CPU_FAILED);
    x265_encoder_close(enc);
    return NULL;
}

static struct cpu422 *cpu_start(unsigned detail) {
    if(detail<5 || detail>30) return NULL;
    struct cpu422 *job=calloc(1,sizeof(*job));
    if(!job) return NULL;
    job->detail=detail;
    atomic_init(&job->state,CPU_IDLE);
    atomic_init(&job->stop,0);
    if(sem_init(&job->start,0,0)) { free(job); return NULL; }
    if(pthread_create(&job->thread,NULL,cpu_run,job)) {
        sem_destroy(&job->start);
        free(job);
        return NULL;
    }
    return job;
}

static void cpu_stop(struct cpu422 *job) {
    if(!job) return;
    atomic_store(&job->stop,1);
    sem_post(&job->start);
    pthread_join(job->thread,NULL);
    sem_destroy(&job->start);
    free(job);
}

static int cpu_submit(struct cpu422 *job,const struct grid *g,const uint8_t *uv) {
    int expected=CPU_IDLE;
    if(!atomic_compare_exchange_strong(&job->state,&expected,CPU_BUSY)) return 0;
    job->obsolete=0;
    job->sof=g->last;
    memcpy(job->steady,g->steady,sizeof(job->steady));
    memcpy(job->uv,uv,sizeof(job->uv));
    if(sem_post(&job->start)) {
        atomic_store(&job->state,CPU_FAILED);
        return 0;
    }
    return 1;
}

// An update is usable only on tiles which have stayed identical since
// submission, even if a tile changed and then reverted during compression.
static int cpu_accept(struct cpu422 *job,struct grid *g,uint8_t *data) {
    if(atomic_load(&job->state)!=CPU_READY) return 0;
    int n=0;
    uint8_t mask[GRID_BYTES]={0};
    unsigned used=0;
    if(!job->bytes) job->oversize++;
    else if(!job->obsolete && g->last>job->sof && g->last-job->sof<=CPU_MAX_AGE_NS) {
        for(int i=0;i<GRID_COUNT;i++) {
            if(grid_has(job->steady,i) && grid_has(g->steady,i) && g->changed[i]<=job->sof) {
                grid_set(mask,i,1);
                used++;
            }
        }
        if(used) {
            memcpy(g->valid,mask,sizeof(mask));
            g->usable=used;
            n=job->bytes;
            memcpy(data,job->data,n);
            job->accepted++;
        }
    }
    if(!n && job->bytes) job->stale++;
    atomic_store(&job->state,CPU_IDLE);
    return n;
}
