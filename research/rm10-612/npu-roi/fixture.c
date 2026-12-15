// SPDX-License-Identifier: GPL-2.0
// Synthetic only. No HDMI, HID, DVBM gate or network. Record raw HEVC for scoring.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/resource.h>
#include <unistd.h>
#define VE_ADAPTIVE 1
#define VE_LAB_INTER 1
#define VE_LAB_STAGED 1
#define VE_HEVC_MAX_KBPS 60000
#include "../../nv12/stream/venc.c"
#include "../dual422/residual.h"
#include "client.h"
#ifdef VE_BLOCK422
#include "../dual422/blocks.h"
#endif

enum { LEFT=320, TOP=320 };
static uint8_t panel[PANEL_W*PANEL_H*2],nv16[P*2],out[P*2],detail[P];

static int64_t ticks(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return t.tv_sec*1000000000LL+t.tv_nsec;
}

static void draw(int i) {
    int step=i<120?i:119;
    for(int y=0;y<PANEL_H;y++) {
        int pos=(TOP+y)*W+LEFT,src=((y+step*3)%PANEL_H)*PANEL_W;
#ifdef VE_BLOCK422
        // A stationary text pane borders a scrolling pane.
        if(y<390) src=y*PANEL_W;
        else src=(390+(y-390+step*3)%390)*PANEL_W;
#endif
        memcpy(nv16+pos,panel+src,PANEL_W);
        memcpy(nv16+P+pos,panel+PANEL_W*PANEL_H+src,PANEL_W);
        uint32_t r=127773u*(uint32_t)(step*PANEL_H+y+1);
        for(int x=800;x<888;x++) {
            r=r*1664525u+1013904223u;
            nv16[pos+x]=60+(r>>25);
        }
    }
}
int main(int argc,char **argv) {
    struct rlimit zero={0,0};
    if(!getuid() || argc!=3 || setrlimit(RLIMIT_CORE,&zero)) return 1;
    int delta=atoi(argv[1]),rate=atoi(argv[2]);
    if(delta>0 || delta<-12 || (rate<5000 || rate>60000)) return 2;
    if(fread(panel,1,sizeof(panel),stdin)!=sizeof(panel)) return 3;
    memset(nv16,46,P);
    memset(nv16+P,128,P);
    struct text_client c={.fd=-1};
    if(delta) text_start(&c);
#ifdef VE_ROI_RGA
    int input=-1;
    uint8_t *source=NULL;
    if(delta) {
        input=scale_alloc(P);
        if(input<0 || c.fd<0) return 11;
        source=mmap(NULL,P,PROT_READ|PROT_WRITE,MAP_SHARED,input,0);
        if(source==MAP_FAILED) return 12;
    }
#endif
#ifdef VE_BLOCK422
    static struct grid g;
    static uint8_t prior[P],packet[SEI_LIMIT];
    unsigned gen=0;
    int last_size=0;
#endif
    Encoder *enc=ve_create_parts(W,H,265,rate,60,23);
    Encoder *aux=ve_create_parts(W,AH,265,30000,1,0);
    if(!enc || !aux) return 4;
    uint8_t *p=mpp_buffer_get_ptr(enc->buffer), *a=mpp_buffer_get_ptr(aux->buffer);
    if(!p || !a) return 5;
    MppEncROIRegion boxes[MAX_BOX];
    int count=0;
    int64_t first=ticks();
    for(int i=0;i<180;i++) {
        int64_t deadline=first+i*16683333LL;
        struct timespec t={deadline/1000000000,deadline%1000000000};
        clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,NULL);
        draw(i);
#ifdef VE_BLOCK422
        int64_t started=ticks();
        if(delta) grid_observe(&g,prior,nv16+P,started,150000000LL);
#endif
#ifdef VE_ROI_RGA
        int64_t now=ticks();
        if(delta && now-c.checked>=99000000LL) {
            if(scale_sync(input,DMA_BUF_SYNC_START|DMA_BUF_SYNC_WRITE)) return 13;
            memcpy(source,nv16,P);
            if(scale_sync(input,DMA_BUF_SYNC_END|DMA_BUF_SYNC_WRITE)) return 13;
        }
        if(delta) text_tick_dma(&c,now,-input-1,0);
#else
        if(delta) text_tick(&c,ticks(),nv16);
#endif
        unsigned nbox=text_install(enc,boxes,&c.map,ticks(),delta);
        count+=!!nbox;
        int update=i==130;
#ifdef VE_BLOCK422
        if(delta) update=grid_due(&g,5000000000LL);
#endif
        if(mpp_buffer_sync_begin(enc->buffer) || (update && mpp_buffer_sync_begin(aux->buffer))) return 6;
        memcpy(p,nv16,P);
        split_uv(nv16+P,p+P,update?a:NULL);
#ifdef VE_BLOCK422
        if(delta && update) grid_neutral(a,g.steady);
#endif
        if(mpp_buffer_sync_end(enc->buffer) || (update && mpp_buffer_sync_end(aux->buffer))) return 7;
        int n=ve_frame(enc,p,P*3/2,out,sizeof(out),0);
        int d=update?ve_frame(aux,a,P/2,detail,sizeof(detail),1):0;
        if(n<6 || (update && d<6)) return 8;
        uint32_t hdr[]={i,n,d,nbox,c.map.infer_us};
#ifdef VE_BLOCK422
        if(update) {
            last_size=d; gen++; g.attempt=started;
            if(delta) { memcpy(g.valid,g.steady,GRID_BYTES); g.usable=g.stable; }
            else { memset(g.valid,255,GRID_BYTES); g.valid[GRID_BYTES-1]=15; g.usable=GRID_COUNT; }
        }
        int idr=!memcmp(out,"\0\0\0\1\100",5);
        int include=update || idr;
        size_t extra=g.usable?grid_sei(packet,sizeof(packet),gen|0x80000000u,detail,
            include?(size_t)last_size:0,g.usable<GRID_COUNT?g.valid:NULL):0;
        if(g.usable && !extra) return 14;
        uint32_t timing[]={(uint32_t)((ticks()-started)/1000),(uint32_t)extra};
        if(fwrite(timing,1,sizeof(timing),stdout)!=sizeof(timing) ||
           fwrite(g.valid,1,GRID_BYTES,stdout)!=GRID_BYTES) return 15;
#endif
        if(fwrite(hdr,1,sizeof(hdr),stdout)!=sizeof(hdr) ||
            fwrite(out,1,n,stdout)!=(size_t)n || fwrite(detail,1,d,stdout)!=(size_t)d) return 9;
    }
    fprintf(stderr,"ROI fixture enabled=%d frames=%d\n",delta,count);
    ve_free(enc);ve_free(aux);text_stop(&c);
#ifdef VE_ROI_RGA
    if(input>=0) { munmap(source,P);close(input); }
#endif
    return fflush(stdout) || (delta && count<90);
}
