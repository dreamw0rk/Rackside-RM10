// SPDX-License-Identifier: GPL-2.0
// RM10 lab. No files, packets or pixel-derived values leave this process.
#include "line-common.h"

// At most one lower region may be pending. The worker only sees private RAM.
struct job {
    Encoder *enc;
    uint8_t *in,*out;
    unsigned seq;
    int height;
    pthread_t thread;
    int running, dma, slot;
};
static void *bottom(void *arg) {
    struct job *j=arg;
    if (j->dma>=0) {
        int imported=0;
        CHECK(ve_frame_dma(j->enc,NULL,FULL,j->out,FULL,0,j->dma,&imported)>0 && imported);
    } else {
        CHECK(ve_frame(j->enc,j->in,W*j->height*3/2,j->out,FULL,0)>0);
    }
    printf("b %u %" PRId64 "\n",j->seq,ns());
    return NULL;
}
static void finish(struct job *j) {
    if (j->running) CHECK(!pthread_join(j->thread,NULL));
    j->running=0;
}
static void release_job(struct job *j, int fd, uint8_t **map,int top) {
    finish(j);
    if (j->slot<0) return;
    struct v4l2_plane plane={0};
    struct v4l2_buffer buf={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
        .memory=V4L2_MEMORY_MMAP,.length=1,.m.planes=&plane,.index=j->slot};
    poison(map[j->slot],top);
    CHECK(!ioctl(fd,VIDIOC_QBUF,&buf));
    j->slot=-1;
}
int main(int argc,char **argv) {
    struct rlimit limit={0,0};
    CHECK(!setrlimit(RLIMIT_CORE,&limit));
    CHECK(getuid()!=0);
    if (argc==3 && !strcmp(argv[1],"crop")) {
        verify_crop(number(argv[2]));
        return 0;
    }
    CHECK(argc==5);
    int frames=number(argv[1]), line=number(argv[2]), top=number(argv[3]), mode=number(argv[4]);
    // 0 timing, 1 copy and check, 2 upper HEVC, 3 two independent HEVC bands,
    // 4 complete HEVC after normal dequeue, 5 pipeline, 6 normal DMA-BUF.
    // 7 copied upper, DMA lower after fence. Keep the slot until the worker finishes.
    // Never send the receiver's incomplete DMA-BUF to MPP.
    CHECK(frames && mode<=7 && (!line || line<=1312));
    CHECK((mode==0 || mode==4 || mode==6) ? !top : top>=160 && !(top%32) && top+96<=line);
    CHECK((mode!=4 && mode!=6) || !line);
    struct utsname u;
    CHECK(!uname(&u) && (!line || !strcmp(u.release,"6.12.69-rm10-slice1")));
    CHECK(!line || setting("RM10_DUMMY_FD")==1);
    CHECK(setting("RM10_WAIT_FD")==line && setting("RM10_LOW_FD")==!!line);
    int fd=open("/dev/kvmd-video",O_NONBLOCK|O_RDWR|O_CLOEXEC);
    CHECK(fd>=0);
    const enum v4l2_buf_type type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    struct v4l2_format format={.type=type};
    struct v4l2_pix_format_mplane *pix=&format.fmt.pix_mp;
    pix->width=W; pix->height=H; pix->pixelformat=V4L2_PIX_FMT_NV12;
    pix->field=V4L2_FIELD_NONE; pix->num_planes=1;
    CHECK(!ioctl(fd,VIDIOC_S_FMT,&format));
    CHECK(pix->width==W && pix->height==H && pix->num_planes==1 &&
          pix->pixelformat==V4L2_PIX_FMT_NV12 && pix->plane_fmt[0].bytesperline==W &&
          pix->plane_fmt[0].sizeimage>=FULL);
    struct v4l2_requestbuffers req={.count=BUFS,.type=type,.memory=V4L2_MEMORY_MMAP};
    CHECK(!ioctl(fd,VIDIOC_REQBUFS,&req) && req.count==BUFS);
    struct v4l2_plane plane={0};
    struct v4l2_buffer buf={.type=type,.memory=req.memory,.length=1,.m.planes=&plane};
    unsigned char *map[BUFS], *tmp=malloc(FULL), *out=malloc(FULL);
    size_t sizes[BUFS];
    CHECK(tmp && out);
    memset(tmp,0,FULL); memset(out,0,FULL);
    Encoder *hi=NULL,*lo=NULL;
    if (mode>=2) {
        hi=ve_create(W,top?top:H,265,top?top*20000/H:20000,60);
        CHECK(hi);
        if (mode==7) lo=cropped(top);
        if (mode==3 || mode==5) { lo=ve_create(W,H-top,265,20000-top*20000/H,60); CHECK(lo); }
    }
    int dma[BUFS];
    struct job job={.enc=lo,.height=H-top,.dma=-1,.slot=-1};
    if (mode==5 || mode==7) {
        job.out=calloc(1,FULL);
        if (mode==5) job.in=calloc(1,FULL);
        CHECK((mode==7 || job.in) && job.out);
    }
    for (int i=0;i<BUFS;i++) {
        buf.index=i;
        CHECK(!ioctl(fd,VIDIOC_QUERYBUF,&buf) && plane.length>=FULL);
        if (mode==6 || mode==7) {
            struct v4l2_exportbuffer ex={.type=type,.index=i,.flags=O_CLOEXEC|O_RDWR};
            CHECK(!ioctl(fd,VIDIOC_EXPBUF,&ex));
            dma[i]=ex.fd;
        }
        sizes[i]=plane.length;
        map[i]=mmap(NULL,plane.length,PROT_READ|PROT_WRITE,MAP_SHARED,fd,plane.m.mem_offset);
        CHECK(map[i]!=MAP_FAILED);
        if (top) poison(map[i],top);
        CHECK(!ioctl(fd,VIDIOC_QBUF,&buf));
    }
    int64_t start=ns();
    CHECK(!ioctl(fd,VIDIOC_STREAMON,&type));
    printf("begin %d %d %d %d %" PRId64 " %" PRId64 "\n",frames,line,top,mode,start,ns());
    unsigned bad=0;
    for (int i=0;i<frames;i++) {
        wait_readable(fd);
        CHECK(!ioctl(fd,VIDIOC_DQBUF,&buf));
        int64_t dq=ns(),fs=1000000000LL*buf.timestamp.tv_sec+buf.timestamp.tv_usec*1000LL;
        CHECK(buf.index<BUFS && !plane.data_offset && plane.bytesused>=FULL &&
              !(buf.flags&V4L2_BUF_FLAG_ERROR));
        unsigned char *p=map[buf.index];
        unsigned seq=buf.sequence, index=buf.index;
        int fence=-1,ready=0;
        int64_t fe=0,copy=0,enc=0,checked=0,enc2=0;
        if (line) {
            memcpy(&fence,buf.timecode.userbits,sizeof(fence));
            CHECK(fence!=fd);
            ready=(int)fence_time(fence,0);
        }
        if (top) {
            snapshot(tmp,p,0,top);
            copy=ns();
            if (hi) {
                CHECK(ve_frame(hi,tmp,W*top*3/2,out,FULL,0)>0);
                enc=ns();
            }
        }
        if (line) {
            wait_readable(fence);
            fe=fence_time(fence,1);
            CHECK(!close(fence));
        }
        if (mode==5 || mode==7) {
            release_job(&job,fd,map,top);
            if (mode==7) {
                job.slot=index;
                job.dma=dma[index];
            } else {
                snapshot(job.in,p,top,H-top);
            }
            job.seq=seq;
            CHECK(!pthread_create(&job.thread,NULL,bottom,&job));
            job.running=1;
        }
        int stale=top && marked(tmp,top);
        int mismatch=top && !same(tmp,p,top);
        checked=ns();
        if (stale || mismatch) ++bad;
        if (mode==3) {
            snapshot(tmp,p,top,H-top);
            CHECK(ve_frame(lo,tmp,W*(H-top)*3/2,out,FULL,0)>0);
            enc2=ns();
        } else if (mode==6) {
            int imported=0;
            CHECK(ve_frame_dma(hi,NULL,FULL,out,FULL,0,dma[index],&imported)>0 && imported);
            enc2=ns();
        } else if (mode==4) {
            CHECK(ve_frame(hi,p,FULL,out,FULL,0)>0);
            enc2=ns();
        }
        if (mode!=7) {
            if (top) poison(p,top);
            CHECK(!ioctl(fd,VIDIOC_QBUF,&buf));
        }
        printf("f %u %u %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64
               " %" PRId64 " %" PRId64 " %d %d %d\n",seq,index,fs,dq,
               copy,enc,fe,checked,enc2,ready,stale,mismatch);
        if (bad) break;
    }
    release_job(&job,fd,map,top);
    free(job.in); free(job.out);
    CHECK(!ioctl(fd,VIDIOC_STREAMOFF,&type));
    if (mode==6 || mode==7) for (int i=0;i<BUFS;i++) CHECK(!close(dma[i]));
    for (int i=0;i<BUFS;i++) CHECK(!munmap(map[i],sizes[i]));
    close(fd);
    ve_free(hi); ve_free(lo); free(tmp); free(out);
    printf("end %u\n",bad);
    return bad ? 2 : 0;
}
