// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <dlfcn.h>
#include <time.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include "im2d.h"

// FD zero is valid. Keep the capture descriptors until the selfpath closes.
enum { SCALE_SIZE=(PIX+4095)&~4095, SOURCE_SIZE=4*PIX };
struct scaler {
    int dst,source[6];
    uint8_t *last;
    void *lib;
    __typeof__(&wrapbuffer_fd_t) wrap;
    __typeof__(&imresize_t) resize;
    uint64_t jobs,elapsed;
};
static inline int scale_alloc(size_t size) {
    int fd=open("/dev/rk_dma_heap/rk-dma-heap-cma",O_RDWR|O_CLOEXEC);
    if(fd<0) return -1;
    struct dma_heap_allocation_data q={.len=size,.fd_flags=O_RDWR|O_CLOEXEC};
    int ret=ioctl(fd,DMA_HEAP_IOCTL_ALLOC,&q);
    close(fd);
    return ret?-1:(int)q.fd;
}
static inline int scale_sync(int fd,uint64_t flags) {
    struct dma_buf_sync op={.flags=flags};
    int rc;
    do rc=ioctl(fd,DMA_BUF_IOCTL_SYNC,&op); while(rc<0 && errno==EINTR);
    return rc;
}
static inline void scale_close(struct scaler *s) {
    for(int i=0;i<6;i++) if(s->source[i]>0) close(s->source[i]-1);
    if(s->dst>0) close(s->dst-1);
    if(s->lib) dlclose(s->lib);
    if(s->jobs) fprintf(stderr,"RGA jobs=%llu total_us=%llu\n",
        (unsigned long long)s->jobs,(unsigned long long)s->elapsed);
    free(s->last);
    *s=(struct scaler){0};
}
static inline int scale_open(struct scaler *s) {
    s->lib=dlopen(ROI_DIR "/librga.so",RTLD_NOW|RTLD_LOCAL);
    if(!s->lib) { fprintf(stderr,"RGA load failed: %s\n",dlerror()); return -1; }
    s->wrap=dlsym(s->lib,"wrapbuffer_fd_t");
    s->resize=dlsym(s->lib,"imresize_t");
    s->last=malloc(PIX);
    if(!s->wrap || !s->resize || !s->last) return -1;
    int fd=scale_alloc(SCALE_SIZE);
    if(fd<0) { perror("RGA CMA");return -1; }
    s->dst=fd+1;
    return fd;
}
// The first plane is tightly packed Y8. Never pass the chroma plane to RGA.
// imresize_t(sync=1) must finish before the capture buffer is requeued.
static inline int scale_luma(struct scaler *s,int capture,unsigned index,
                             const uint8_t *pixels,int compare) {
    if(index>=6 || !s->dst) return -1;
    if(capture>=0 && !s->source[index]) {
        struct v4l2_exportbuffer e={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
            .index=index,.plane=0,.flags=O_RDWR|O_CLOEXEC};
        if(ioctl(capture,VIDIOC_EXPBUF,&e)) { perror("RGA EXPBUF");return -1; }
        s->source[index]=e.fd+1;
    }
    int src=capture<0?-capture-1:s->source[index]-1,dst=s->dst-1;
    struct timespec ta,tb;
    clock_gettime(CLOCK_MONOTONIC,&ta);
    int fmt=RK_FORMAT_YCbCr_400;
    rga_buffer_t a=s->wrap(src,2304,1440,2304,1440,fmt);
    rga_buffer_t b=s->wrap(dst,IN_W,IN_H,IN_W,IN_H,fmt);
    int rc=s->resize(a,b,0,0,IM_INTERP_DEFAULT,1);
    if(rc!=IM_STATUS_SUCCESS) { fprintf(stderr,"RGA resize error=%d\n",rc);return -1; }
    clock_gettime(CLOCK_MONOTONIC,&tb);
    s->jobs++;
    s->elapsed+=((tb.tv_sec-ta.tv_sec)*1000000000LL+tb.tv_nsec-ta.tv_nsec)/1000;
    if(scale_sync(dst,DMA_BUF_SYNC_START|DMA_BUF_SYNC_READ)) return -1;
    int changed=!compare || memcmp(s->last,pixels,PIX);
    if(changed) memcpy(s->last,pixels,PIX);
    if(scale_sync(dst,DMA_BUF_SYNC_END|DMA_BUF_SYNC_READ)) return -1;
    return !!changed;
}
