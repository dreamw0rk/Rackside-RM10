// SPDX-License-Identifier: GPL-2.0
// Secondary ISP35 path. Never reconfigure mainpath or fall back to NV12.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

struct side_cam {
    int fd, streaming;
    unsigned count;
    uint8_t *ptr[6];
    size_t len[6];
};
static const enum v4l2_buf_type side_type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
static int side_queue(struct side_cam *s,unsigned i) {
    struct v4l2_plane plane={0};
    struct v4l2_buffer b={.type=side_type,.index=i,.memory=V4L2_MEMORY_MMAP,
                          .length=1,.m.planes=&plane};
    return ioctl(s->fd,VIDIOC_QBUF,&b);
}
static void side_close(struct side_cam *s) {
    if(s->streaming) ioctl(s->fd,VIDIOC_STREAMOFF,&side_type);
    for(unsigned i=0;i<s->count;i++)
        if(s->ptr[i] && s->ptr[i]!=MAP_FAILED) munmap(s->ptr[i],s->len[i]);
    if(s->fd>=0) close(s->fd);
    *s=(struct side_cam){.fd=-1};
}
static int side_open(struct side_cam *s) {
    *s=(struct side_cam){.fd=open("/dev/video12",O_RDWR|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW)};
    if(s->fd<0) return -1;
    struct v4l2_capability cap={0};
    if(ioctl(s->fd,VIDIOC_QUERYCAP,&cap)<0 || !strstr((char *)cap.card,"selfpath")) goto fail;
    struct v4l2_format fmt={.type=side_type};
    struct v4l2_pix_format_mplane *p=&fmt.fmt.pix_mp;
    p->width=W; p->height=H; p->field=V4L2_FIELD_NONE;
    p->pixelformat=V4L2_PIX_FMT_NV16;
    if(ioctl(s->fd,VIDIOC_S_FMT,&fmt)<0 || p->width!=W || p->height!=H ||
       p->num_planes!=1 || p->pixelformat!=V4L2_PIX_FMT_NV16 ||
       p->plane_fmt[0].bytesperline!=W || p->plane_fmt[0].sizeimage!=2*W*H) goto fail;
    struct v4l2_requestbuffers q={.type=side_type,.memory=V4L2_MEMORY_MMAP,.count=4};
    if(ioctl(s->fd,VIDIOC_REQBUFS,&q)<0 || q.count<3 || q.count>6) goto fail;
    s->count=q.count;
    for(unsigned i=0;i<s->count;i++) {
        struct v4l2_plane plane={0};
        struct v4l2_buffer b={.type=side_type,.index=i,.memory=q.memory,.length=1,.m.planes=&plane};
        if(ioctl(s->fd,VIDIOC_QUERYBUF,&b)<0 || plane.length<2*W*H) goto fail;
        s->len[i]=plane.length;
        s->ptr[i]=mmap(NULL,plane.length,PROT_READ|PROT_WRITE,MAP_SHARED,s->fd,plane.m.mem_offset);
        if(s->ptr[i]==MAP_FAILED || side_queue(s,i)) goto fail;
    }
    if(ioctl(s->fd,VIDIOC_STREAMON,&side_type)<0) goto fail;
    s->streaming=1;
    return 0;
fail:
    fprintf(stderr,"NV16 selfpath unavailable (%d)\n",errno);
    side_close(s);
    return -1;
}
// 1=ready, 0=not yet available, -1=terminate this optional capture.
static int side_next(struct side_cam *s,struct v4l2_buffer *b) {
    struct v4l2_plane plane={0};
    *b=(struct v4l2_buffer){.type=side_type,.memory=V4L2_MEMORY_MMAP,.length=1,.m.planes=&plane};
    int rc=ioctl(s->fd,VIDIOC_DQBUF,b);
    b->m.planes=NULL;
    if(rc<0) return errno==EAGAIN || errno==EINTR ? 0 : -1;
    if(b->index>=s->count || plane.bytesused!=2*W*H || plane.data_offset ||
       (b->flags&V4L2_BUF_FLAG_ERROR)) return -1;
    return 1;
}
