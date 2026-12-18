// SPDX-License-Identifier: GPL-2.0
// Shared by both RM10 probes. Default is a local 20 Mbps, GOP 60 test.
#ifndef LAB_RATE
#define LAB_RATE 20000
#define LAB_GOP 60
#endif
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/sync_file.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#define VE_LAB_BAND 1
#include "../nv12/stream/venc.c"

#include "isp-size.h"
enum { W = RM10_WIDTH, H = RM10_HEIGHT, UV = W*H, FULL = UV*3/2, BUFS = 6 };
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"probe failed at %d (%s), errno %d\n", \
    __LINE__, #x, errno); exit(1); } } while (0)
static inline int64_t ns(void) {
    struct timespec t;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &t));
    return t.tv_sec*1000000000LL+t.tv_nsec;
}
static inline void wait_readable(int fd) {
    struct pollfd p = { .fd=fd, .events=POLLIN };
    CHECK(poll(&p,1,1500)==1 && (p.revents&POLLIN) && !(p.revents&(POLLHUP|POLLERR|POLLNVAL)));
}
static inline int64_t fence_time(int fd, int done) {
    struct sync_fence_info one = {0};
    struct sync_file_info info = { .num_fences=1, .sync_fence_info=(uintptr_t)&one };
    CHECK(fd>2 && !ioctl(fd,SYNC_IOC_FILE_INFO,&info));
    CHECK(info.num_fences==1 && !strcmp(one.driver_name,"rkcif"));
    CHECK(info.status>=0 && one.status>=0);
    if (!done) return info.status;
    CHECK(info.status==1 && one.status==1 && one.timestamp_ns>0);
    return one.timestamp_ns;
}
static inline int setting(const char *name) {
    // The launcher opens both root-only sysfs knobs read-only before dropping privileges.
    const char *raw=getenv(name);
    CHECK(raw);
    int fd=atoi(raw), flags=fcntl(fd,F_GETFL);
    CHECK(fd>2 && flags>=0 && (flags&O_ACCMODE)==O_RDONLY);
    FILE *f=fdopen(fd,"r");
    int n;
    CHECK(f && fscanf(f,"%d",&n)==1);
    fclose(f);
    return n;
}
static inline int number(const char *s) {
    char *end;
    long v=strtol(s,&end,10);
    CHECK(*s && !*end && v>=0 && v<=4096);
    return (int)v;
}
static void snapshot(uint8_t *dst,const uint8_t *src,int y,int h) {
    memcpy(dst,src+W*y,W*h);
    memcpy(dst+W*h,src+UV+W*y/2,W*h/2);
}
static inline int same(const uint8_t *a,const uint8_t *b,int h) {
    return !memcmp(a,b,W*h) && !memcmp(a+W*h,b+UV,W*h/2);
}
// Poison a small area of each row while the application owns this buffer.
// A static desktop otherwise hides a one-frame offset in the DMA slot.
static const unsigned char mark[16]={0,255,0,255,255,0,255,0,0,0,255,255,0,255,255,0};
static inline void poison(uint8_t *buf,int h) {
    for (int y=0;y<h;y++) memcpy(buf+W*y,mark,sizeof(mark));
    for (int y=0;y<h/2;y++) memcpy(buf+UV+W*y,mark,sizeof(mark));
}
static inline int marked(const uint8_t *a,int h) {
    for (int y=0;y<h*3/2;y++) if (!memcmp(a+W*y,mark,sizeof(mark))) return 1;
    return 0;
}
static Encoder *cropped_gop(int top,int gop) {
    CHECK(top>=160 && top<=1216 && !(top%32));
    Encoder *v=ve_create(W,H-top,265,LAB_RATE-top*LAB_RATE/H,gop);
    CHECK(v && !mpp_enc_cfg_set_s32(v->cfg,"prep:ver_stride",H));
    CHECK(!v->api->control(v->ctx,MPP_ENC_SET_CFG,v->cfg));
    v->source_y=top;
    return v;
}
static Encoder *cropped(int top) { return cropped_gop(top,LAB_GOP); }
// Two independent encoders, identical pixels. Non-uniform Y and UV catch
// a wrong starting row, an ignored crop, or an incorrect chroma offset.
static inline void verify_crop(int top) {
    Encoder *a=cropped(top), *b=ve_create(W,H-top,265,LAB_RATE-top*LAB_RATE/H,LAB_GOP);
    MppBuffer whole=NULL;
    CHECK(b && !mpp_buffer_get(a->group,&whole,FULL));
    uint8_t *dst=mpp_buffer_get_ptr(whole), *src=malloc(FULL), *copy=malloc(FULL);
    uint8_t *oa=malloc(FULL), *ob=malloc(FULL);
    CHECK(dst && src && copy && oa && ob);
    for (int i=0;i<5;i++) {
        for (int y=0;y<H*3/2;y++) for (int x=0;x<W;x++)
            src[W*y+x]=(uint8_t)(x/33 + (x%2)*35 + y/13 + i*11 + 37*(y>=H));
        snapshot(copy,src,top,H-top);
        CHECK(!mpp_buffer_sync_begin(whole));
        memcpy(dst,src,FULL);
        CHECK(!mpp_buffer_sync_end(whole));
        int imported=0;
        int la=ve_frame_dma(a,NULL,FULL,oa,FULL,0,mpp_buffer_get_fd(whole),&imported);
        int lb=ve_frame(b,copy,W*(H-top)*3/2,ob,FULL,0);
        CHECK(imported && la>0 && la==lb && !memcmp(oa,ob,la));
    }
    mpp_buffer_put(whole); ve_free(a); ve_free(b);
    free(src); free(copy); free(oa); free(ob);
    printf("crop %d 5 OK\n",top);
}
