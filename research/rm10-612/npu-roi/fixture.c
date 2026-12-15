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
    if(delta>0 || delta<-12 || (rate!=60000 && rate!=20000)) return 2;
    if(fread(panel,1,sizeof(panel),stdin)!=sizeof(panel)) return 3;
    memset(nv16,46,P);
    memset(nv16+P,128,P);
    struct text_client c={.fd=-1};
    if(delta) text_start(&c);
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
        if(delta) text_tick(&c,ticks(),nv16);
        unsigned nbox=text_install(enc,boxes,&c.map,ticks(),delta);
        count+=!!nbox;
        int update=i==130;
        if(mpp_buffer_sync_begin(enc->buffer) || (update && mpp_buffer_sync_begin(aux->buffer))) return 6;
        memcpy(p,nv16,P);
        split_uv(nv16+P,p+P,update?a:NULL);
        if(mpp_buffer_sync_end(enc->buffer) || (update && mpp_buffer_sync_end(aux->buffer))) return 7;
        int n=ve_frame(enc,p,P*3/2,out,sizeof(out),0);
        int d=update?ve_frame(aux,a,P/2,detail,sizeof(detail),1):0;
        if(n<6 || (update && d<6)) return 8;
        uint32_t hdr[]={i,n,d,nbox,c.map.infer_us};
        if(fwrite(hdr,1,sizeof(hdr),stdout)!=sizeof(hdr) ||
            fwrite(out,1,n,stdout)!=(size_t)n || fwrite(detail,1,d,stdout)!=(size_t)d) return 9;
    }
    fprintf(stderr,"ROI fixture enabled=%d frames=%d\n",delta,count);
    ve_free(enc);ve_free(aux);text_stop(&c);
    return fflush(stdout) || (delta && count<90);
}
