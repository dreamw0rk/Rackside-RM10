// SPDX-License-Identifier: GPL-2.0
// Synthetic only. An unprivileged process, no access to any camera API or HID.
#define VE_HEVC_MAX_KBPS 60000
#define VE_HEVC_TEXT 1
#define VE_LAB_STAGED 1
#include "../../nv12/stream/venc.c"
#include "residual.h"
#include <sys/resource.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>

enum { TOP = 378, PERIOD = 180, MAX_AU = 2*P, PINGS = 24 };
static uint8_t panel[2*PANEL_W*PANEL_H], nv16[2*P];
typedef struct {
    Encoder *enc;
    uint8_t *mapped;
    int size;
    uint8_t au[MAX_AU];
    uint64_t done;
} Track;
static Track main_track, detail;

static uint64_t us(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) exit(11);
    return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}

static void send_bytes(const void *p,size_t n) {
    if (fwrite(p,1,n,stdout)!=n) exit(12);
}

static void sync_clock(void) {
    for (int i=0;i<PINGS;i++) {
        if (getchar()!='p') exit(13);
        uint64_t t=us();
        send_bytes(&t,sizeof(t));
        if (fflush(stdout)) exit(14);
    }
}

// Same NV16 source for both paths. Three-row scroll to alternate chroma phase.
static void scene(int i) {
    int n=i%PERIOD;
    if (n>119) n=119;
    int x=40+10*(n<=60 ? n : 120-n);
    for (int y=0;y<PANEL_H;y++) {
        int start=(TOP+y)*W, off=((y+3*n)%PANEL_H)*PANEL_W;
        memset(nv16+start,46,W);
        memset(nv16+P+start,128,W);
        memcpy(nv16+start+x,panel+off,PANEL_W);
        memcpy(nv16+P+start+x,panel+PANEL_W*PANEL_H+off,PANEL_W);
        uint32_t r=127773u*(uint32_t)(n*PANEL_H+y+1);
        for (int j=0;j<88;j++) {
            r=r*1664525u+1013904223u;
            nv16[start+x+j+800]=60+(r>>25);
        }
    }
}

static void setup(Track *s, int height, int rate, int rows) {
    s->enc=ve_create_parts(W,height,265,rate,60,rows);
    if (!s->enc || !(s->mapped=mpp_buffer_get_ptr(s->enc->buffer))) exit(15);
}

static void *encode(void *arg) {
    Track *s=arg;
    s->size=ve_frame(s->enc,s->mapped,W*s->enc->h*3/2,s->au,MAX_AU,0);
    s->done=us();
    if (s->size<6 || s->size>MAX_AU) exit(16);
    return NULL;
}

static void pack(int dual) {
    if (mpp_buffer_sync_begin(main_track.enc->buffer) ||
        (dual && mpp_buffer_sync_begin(detail.enc->buffer))) exit(17);
    memcpy(main_track.mapped,nv16,P);
    split_uv(nv16+P,main_track.mapped+P,dual ? detail.mapped : NULL);
    if (mpp_buffer_sync_end(main_track.enc->buffer) ||
        (dual && mpp_buffer_sync_end(detail.enc->buffer))) exit(18);
}

#ifdef DMA_REPLAY
// Pre-fill a small DMA ring to isolate the MPP limit from scene generation.
enum { QUEUE = 8 };
static MppBuffer ring[2][QUEUE];
static void select_slot(int idx,int mode,int allocate) {
    Track *ts[]={&main_track,&detail};
    for (int k=0;k<1+!!mode;k++) {
        Track *s=ts[k];
        if (allocate) {
            if (!idx) ring[k][0]=s->enc->buffer;
            else if (mpp_buffer_get(s->enc->group,&ring[k][idx],
                    mpp_buffer_get_size(ring[k][0]))) exit(21);
        }
        s->enc->buffer=ring[k][idx];
        s->mapped=mpp_buffer_get_ptr(s->enc->buffer);
        if (!s->mapped) exit(22);
    }
}
static void prefill(int mode) {
    for (int i=0;i<QUEUE;i++) {
        select_slot(i,mode,1);
        scene(i);
        pack(mode);
    }
}
static void cleanup(int mode) {
    select_slot(0,mode,0);
    for (int i=1;i<QUEUE;i++)
        for (int k=0;k<1+!!mode;k++) mpp_buffer_put(ring[k][i]);
}
#endif

// Native little endian. One record is one matched pair. In throughput mode
// suppress all access units so the SSH pipe cannot limit the encoder.
int main(int argc,char **argv) {
    struct rlimit none={0,0};
    if (argc!=4 || isatty(1) || !getuid() || setrlimit(RLIMIT_CORE,&none)) return 2;
    int mode=atoi(argv[1]), frames=atoi(argv[2]), stream=atoi(argv[3]);
    if (mode<0 || mode>2 || frames<1 || frames>720 || (stream!=0 && stream!=1)) return 3;
    FILE *fp=fopen("panel.nv16","rb");
    if (!fp || fread(panel,1,sizeof(panel),fp)!=sizeof(panel) || fgetc(fp)!=EOF) return 4;
    fclose(fp);
    memset(nv16,46,P);
    memset(nv16+P,128,P);
    setup(&main_track,H,60000,23);
    if (mode) setup(&detail,AH,20000,0);
#ifdef DMA_REPLAY
    prefill(mode);
#endif
    send_bytes("D422",4);
    if (fflush(stdout)) return 5;
    sync_clock();
    uint64_t next=us();
    for (int i=0;i<frames;i++) {
#ifdef DMA_REPLAY
        int k=i%(2*QUEUE-2);
        select_slot(k<QUEUE ? k : 2*QUEUE-2-k,mode,0);
#else
        scene(i);
#endif
        uint64_t ready=us();
        if (stream && ready<next) {
            struct timespec target={next/1000000,(next%1000000)*1000};
            int err;
            do err=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&target,NULL); while (err==EINTR);
            if (err) return 6;
        }
        uint64_t start=us();
        next+=16666+(i%3!=0);
        if (next<start) next=start;
#ifndef DMA_REPLAY
        pack(mode);
#endif
        uint64_t packed=us();
        pthread_t worker;
        if (mode==2 && pthread_create(&worker,NULL,encode,&detail)) return 7;
        encode(&main_track);
        if (mode==1) encode(&detail);
        if (mode==2 && pthread_join(worker,NULL)) return 8;
        uint64_t header[]={i,ready,start,packed,main_track.done,detail.done,us(),
                           (uint64_t)main_track.size,(uint64_t)detail.size};
        send_bytes(header,sizeof(header));
        if (stream) {
            send_bytes(main_track.au,main_track.size);
            if (mode) send_bytes(detail.au,detail.size);
            if (fflush(stdout)) return 9;
        }
    }
    if (fflush(stdout)) return 10;
    sync_clock();
#ifdef DMA_REPLAY
    cleanup(mode);
#endif
    ve_free(detail.enc);
    ve_free(main_track.enc);
    return 0;
}
