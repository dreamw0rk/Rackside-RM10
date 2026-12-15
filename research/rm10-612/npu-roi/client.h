// SPDX-License-Identifier: GPL-2.0
// One outstanding luma buffer. All IPC in the capture path is non-blocking.
#pragma once
#include "tiles.h"
#include <arm_neon.h>
#include <sys/mman.h>
#include <sys/un.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <signal.h>

#ifndef ROI_DIR
#define ROI_DIR "/run/rm10-roi"
#endif
#ifdef VE_ROI_RGA
#include "rga-scale.h"
#endif
struct text_client {
#ifdef VE_ROI_RGA
    struct scaler scale;
#endif
    int fd,busy;
    int64_t last,checked;
    uint8_t *pixels;
    struct text_map map;
};

static void text_stop(struct text_client *c) {
#ifdef VE_ROI_RGA
    scale_close(&c->scale);
#endif
    if(c->fd>=0) close(c->fd);
    if(c->pixels && c->pixels!=MAP_FAILED) munmap(c->pixels,PIX);
    *c=(struct text_client){.fd=-1};
}
static void text_start(struct text_client *c) {
    *c=(struct text_client){.fd=-1};
    int pair[2];
    if(socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)) return;
    c->fd=pair[0];
    int conn=-1,ok=0;
#ifdef VE_ROI_RGA
    int mem=scale_open(&c->scale);
    if(mem<0) goto fail;
    c->pixels=mmap(NULL,PIX,PROT_READ,MAP_SHARED,mem,0);
    if(c->pixels==MAP_FAILED) goto fail;
#else
    int mem=memfd_create("rm10-luma",MFD_CLOEXEC|MFD_ALLOW_SEALING);
    if(mem<0 || ftruncate(mem,PIX)) goto fail;
    c->pixels=mmap(NULL,PIX,PROT_READ|PROT_WRITE,MAP_SHARED,mem,0);
    if(c->pixels==MAP_FAILED) goto fail;
    if(fcntl(mem,F_ADD_SEALS,F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL)<0) goto fail;
#endif
    conn=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    struct sockaddr_un addr={.sun_family=AF_UNIX,.sun_path=ROI_DIR "/roi.sock"};
    if(conn<0 || connect(conn,(struct sockaddr*)&addr,sizeof(addr))) goto fail;
    struct iovec payload={(void*)"R",1};
    int fds[2]={pair[1],mem};
    union {struct cmsghdr align; char buf[CMSG_SPACE(sizeof(fds))];} buf={0};
    struct msghdr msg={.msg_iov=&payload,.msg_iovlen=1,.msg_control=buf.buf,.msg_controllen=sizeof(buf.buf)};
    struct cmsghdr *hdr=CMSG_FIRSTHDR(&msg);
    hdr->cmsg_level=SOL_SOCKET;hdr->cmsg_type=SCM_RIGHTS;hdr->cmsg_len=CMSG_LEN(sizeof(fds));
    memcpy(CMSG_DATA(hdr),fds,sizeof(fds));
    ok=sendmsg(conn,&msg,MSG_DONTWAIT|MSG_NOSIGNAL)==1;
fail:
    if(conn>=0) close(conn);
    close(pair[1]);
#ifndef VE_ROI_RGA
    if(mem>=0) close(mem);
#endif
    if(!ok) text_stop(c);
}

#ifndef VE_ROI_RGA
static inline int half_luma(uint8_t *out,const uint8_t *src) {
    uint8x8_t changed=vdup_n_u8(0);
    for(int y=0;y<IN_H;y++,src+=4*IN_W,out+=IN_W) {
        for(int x=0;x<IN_W;x+=8) {
            uint16x8_t a=vpaddlq_u8(vld1q_u8(src+2*x));
            uint16x8_t b=vpaddlq_u8(vld1q_u8(src+2*x+2*IN_W));
            uint8x8_t v=vrshrn_n_u16(vaddq_u16(a,b),2);
            changed=vorr_u8(changed,veor_u8(vld1_u8(out+x),v));
            vst1_u8(out+x,v);
        }
    }
    return vmaxv_u8(changed)!=0;
}
static void text_tick(struct text_client *c,int64_t sof,const uint8_t *pic) {
#else
static void text_tick_dma(struct text_client *c,int64_t sof,int capture,unsigned index) {
#endif
    if(c->fd<0) return;
    if(c->busy) {
        struct text_map update;
        ssize_t n=recv(c->fd,&update,sizeof(update),MSG_DONTWAIT|MSG_TRUNC);
        if(n<0 && (errno==EAGAIN || errno==EINTR)) {
            if(sof-c->last>2000000000LL) text_stop(c);
            return;
        }
        if(n!=sizeof(update) || update.sof!=c->last) { text_stop(c);return; }
        c->map=text_valid(&update,sof)?update:(struct text_map){0};
        c->busy=0;
    }
    if(c->checked && sof-c->checked<99000000LL) return;
    c->checked=sof;
    // A full match of the model input allows reuse. Force a fresh
    // inference at least once a second to notice a lost worker.
#ifdef VE_ROI_RGA
    int changed=scale_luma(&c->scale,capture,index,c->pixels,c->map.sof!=0);
    if(changed<0) { text_stop(c);return; }
#else
    int changed=half_luma(c->pixels,pic);
#endif
    if(!changed && c->map.sof && sof>=c->last &&
       sof-c->last<1000000000LL) {
        c->map.sof=sof;
        c->map.infer_us=0;
        return;
    }
    if(send(c->fd,&sof,sizeof(sof),MSG_NOSIGNAL|MSG_DONTWAIT)!=sizeof(sof)) {
        text_stop(c);return;
    }
    c->last=sof;
    c->busy=1;
}

static inline unsigned text_install(Encoder *enc,MppEncROIRegion *regions,
                                    const struct text_map *m,int64_t now,int delta) {
    unsigned count=m && text_valid(m,now) && delta>=-12 && delta<0 ? m->count : 0;
    for(unsigned i=0;i<count;i++) {
        struct box b=m->box[i];
        regions[i]=(MppEncROIRegion){.x=b.x,.y=b.y,.w=b.w,.h=b.h,.quality=delta};
    }
    enc->roi=(MppEncROICfg){.number=count,.regions=regions};
    return count;
}
