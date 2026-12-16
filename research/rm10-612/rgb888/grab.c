// SPDX-License-Identifier: GPL-2.0
// Run only as an unprivileged child. Send one checked DMA buffer to
// the local validator through stdout. Timing metadata goes to stderr.
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#define REQUIRE(v) do{if(!(v)){fprintf(stderr,"failed line %d errno %d\n",__LINE__,errno);return 2;}}while(0)
int main(int argc, char **argv) {
    const struct rlimit no_core={0,0};
    REQUIRE(getuid()!=0 && !setrlimit(RLIMIT_CORE,&no_core));
    REQUIRE(argc==2 && (!strcmp(argv[1],"rgb") || !strcmp(argv[1],"yuv")));
    int rgb=!strcmp(argv[1],"rgb");
    const unsigned fourcc=rgb?V4L2_PIX_FMT_RGB24:V4L2_PIX_FMT_UYVY;
#ifdef RM10_WIDE444
    enum { WIDTH=2304, HEIGHT=1440 };
#else
    enum { WIDTH=1920, HEIGHT=1080 };
#endif
    const unsigned stride=WIDTH*(rgb?3:2), bytes=stride*HEIGHT;
#ifdef RM10_MARKERS
    REQUIRE(rgb);
    const int count=368;
    alarm(12);
#else
    const int count=17;
    alarm(5);
#endif
    int fd=open("/dev/video0",O_RDWR|O_NONBLOCK|O_CLOEXEC);
    REQUIRE(fd>=0);
    enum v4l2_buf_type type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    struct v4l2_format f={.type=type};
    struct v4l2_pix_format_mplane *p=&f.fmt.pix_mp;
    p->width=WIDTH; p->height=HEIGHT; p->field=V4L2_FIELD_NONE;
    p->pixelformat=fourcc; p->num_planes=1;
    REQUIRE(!ioctl(fd,VIDIOC_S_FMT,&f));
    fprintf(stderr,"CIF %ux%u %.4s stride=%u size=%u\n",p->width,p->height,
            (char*)&p->pixelformat,p->plane_fmt[0].bytesperline,p->plane_fmt[0].sizeimage);
    REQUIRE(p->width==WIDTH && p->height==HEIGHT && p->num_planes==1 &&
            p->pixelformat==fourcc && p->plane_fmt[0].bytesperline==stride &&
            p->plane_fmt[0].sizeimage>=bytes);
    struct v4l2_requestbuffers req={.type=type,.memory=V4L2_MEMORY_MMAP,.count=4};
    REQUIRE(!ioctl(fd,VIDIOC_REQBUFS,&req) && req.count>=3 && req.count<=4);
    uint8_t *map[4];
    unsigned size[4];
    for(unsigned i=0;i<req.count;i++) {
        struct v4l2_plane pl={0};
        struct v4l2_buffer b={.index=i,.type=type,.memory=req.memory,.length=1,.m.planes=&pl};
        REQUIRE(!ioctl(fd,VIDIOC_QUERYBUF,&b) && pl.length>=bytes);
        size[i]=pl.length;
        map[i]=mmap(NULL,pl.length,PROT_READ|PROT_WRITE,MAP_SHARED,fd,pl.m.mem_offset);
        REQUIRE(map[i]!=MAP_FAILED && !ioctl(fd,VIDIOC_QBUF,&b));
    }
    REQUIRE(!ioctl(fd,VIDIOC_STREAMON,&type));
    unsigned start_seq=0,last_seq=0;
    int64_t start_ts=0,end_ts=0;
    uint8_t *frame=NULL;
    for(int i=0;i<count;i++) {
        struct v4l2_plane pl={0};
        struct v4l2_buffer b={.type=type,.memory=req.memory,.length=1,.m.planes=&pl};
        struct pollfd poller={.fd=fd,.events=POLLIN};
        REQUIRE(poll(&poller,1,1250)>0 && !ioctl(fd,VIDIOC_DQBUF,&b));
        REQUIRE(b.index<req.count && !(b.flags&V4L2_BUF_FLAG_ERROR) &&
                !pl.data_offset && pl.bytesused>=bytes && pl.bytesused<=size[b.index]);
        end_ts=b.timestamp.tv_sec*1000000LL+b.timestamp.tv_usec;
        if(i==4){start_ts=end_ts;start_seq=b.sequence;}
        if(i>4) REQUIRE(b.sequence==last_seq+1);
        last_seq=b.sequence;
#ifdef RM10_MARKERS
        inspect(map[b.index],i);
#endif
        if(i==count-1){frame=map[b.index];break;}
        REQUIRE(!ioctl(fd,VIDIOC_QBUF,&b));
    }
    REQUIRE(!ioctl(fd,VIDIOC_STREAMOFF,&type));
    REQUIRE(frame && last_seq-start_seq==(unsigned)(count-5) && end_ts>start_ts);
    double fps=(count-5)*1e6/(double)(end_ts-start_ts);
    fprintf(stderr,"sequence=%u..%u fps=%.3f\n",start_seq,last_seq,fps);
    REQUIRE(fps>59 && fps<61);
#ifdef RM10_MARKERS
    fprintf(stderr,"qualified=%d rejected=%d counter_changes=%d\n",passes,failures,changes);
    fprintf(stderr,"separate_geometry_only=%d\n",obscured);
    if(obscured==count-8 && changes>30) return 42;
    REQUIRE(passes==count-8 && failures==0 && changes>30);
#else
    REQUIRE(fwrite(frame,1,bytes,stdout)==bytes && !fflush(stdout));
#endif
    for(unsigned i=0;i<req.count;i++) munmap(map[i],size[i]);
    close(fd);
    return 0;
}
