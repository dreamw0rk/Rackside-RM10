// SPDX-License-Identifier: GPL-2.0
// Lab only. A single encrypted Moonlight video track via the server's
// private input pipe. Never write video to the numeric trace.
#define VE_HEVC_MAX_KBPS 60000
#define LAB_RATE 60000
#define VE_LAB_INTER 1
#define LAB_GOP 1
#define VE_LAB_STAGED 1
#include "line-common.h"
#include "inter-pair.h"
#include "rm10-gate.h"
#include <sys/stat.h>
#include <signal.h>
#include <semaphore.h>

enum { TOP=448, LINE=576, EDGE=160, NORMAL=0, IDR=1, LATE=2, EARLY=3, FAST=4, FAST_LATE=5, STAGED=6, CACHE=7, QUIET=8, UPPER=9, OVERLAP=10, MEMO=11, INTER=12, SERIAL_P=13 };
static int wire,gate=-1;
static void permit(unsigned op,int fence,unsigned slot,unsigned height) {
    struct rm10_band req={.fence_fd=fence,.index=slot,.height=height};
    CHECK(!ioctl(gate,op,&req));
}
static void protect_edge(Encoder *v,unsigned y) {
    v->region=(MppEncROIRegion){.x=0,.y=y,.w=W,.h=EDGE,.intra=1};
    v->roi=(MppEncROICfg){.number=1,.regions=&v->region};
}
// Keep both MPP results intact. writev can return a short write even on a pipe.
static void send_vec(struct iovec *v,int count) {
    while (count) {
        ssize_t n=writev(wire,v,count);
        if (n<0 && errno==EINTR) continue;
        if (n<0 && errno==EPIPE) { wire=-1; return; }
        CHECK(n>0);
        while (count && (size_t)n>=v->iov_len) {
            n-=v->iov_len; v++; count--;
        }
        if (n) {
            CHECK(count>0);
            v->iov_base=(uint8_t *)v->iov_base+n;
            v->iov_len-=n;
        }
    }
}
// Same little-endian header as source.py. Pass SOF through to live.socket.
static void publish(unsigned seq,int64_t sof,int64_t end,const uint8_t *p,int n,int key,struct idr_parts *parts) {
    CHECK(n>0 && n<=FULL && sof>0 && sof<end);
    uint8_t hdr[13];
    int64_t us=sof/1000;
    memcpy(hdr,&n,4); memcpy(hdr+4,&us,8); hdr[12]=4|key;
    int64_t packed=ns();
    struct iovec v[5]={{hdr,sizeof(hdr)},{(void *)p,(size_t)n}};
    if (parts) memcpy(v+1,parts->vec,sizeof(parts->vec));
    send_vec(v,parts?5:2);
    if (wire>=0) printf("u %u %" PRId64 " %" PRId64 " %" PRId64 " %d %d\n",
                        seq,end,packed,ns(),n,key);
}
struct pair_job {
    Encoder *lo;
    pthread_t tid;
    sem_t verified;
    int overlap;
    int active,slot,fd,n,lower_n,reuse,skip;
    int inter,fence,poc;
    uint8_t *upper,*lower,*joined;
    unsigned seq;
    int64_t sof;
};
static void *encode_lower(void *arg) {
    struct pair_job *j=arg;
    int imported=0;
    if (j->fence>=0) permit(RM10_ARM,j->fence,j->slot,H-TOP);
    int n=j->reuse ? j->lower_n :
        ve_frame_dma(j->lo,NULL,FULL,j->lower,FULL,!j->inter,j->fd,&imported);
    int64_t end=ns();
    CHECK((j->reuse || imported) && n>0);
    if (j->fence>=0) {
        permit(RM10_DONE,j->fence,j->slot,H-TOP);
        CHECK(!close(j->fence));
        j->fence=-1;
    }
    j->lower_n=n;
    if (j->skip) return NULL;
    if (j->overlap) CHECK(!sem_wait(&j->verified));
    if (j->inter) {
        struct inter_parts pair;
        size_t len=inter_pair(&pair,FULL,j->upper,j->n,j->lower,n,j->poc);
        CHECK(len && len<=FULL);
        publish(j->seq,j->sof,end,NULL,(int)len,!j->poc,&pair.idr);
        return NULL;
    }
    struct idr_parts parts;
    size_t len=j->joined ? idr_pair(j->joined,FULL,j->upper,j->n,j->lower,n)
                         : idr_parts(&parts,FULL,j->upper,j->n,j->lower,n);
    CHECK(len && len<=FULL);
    publish(j->seq,j->sof,end,j->joined,(int)len,1,j->joined?NULL:&parts);
    return NULL;
}
static void requeue(int fd,int slot,uint8_t **map,int stamp) {
    struct v4l2_plane plane={0};
    struct v4l2_buffer buf={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
        .memory=V4L2_MEMORY_MMAP,.length=1,.m.planes=&plane,.index=slot};
    if (stamp) poison(map[slot],TOP);
    CHECK(!ioctl(fd,VIDIOC_QBUF,&buf));
}
static void drain(struct pair_job *j,int fd,uint8_t **map) {
    if (!j->active) return;
    CHECK(!pthread_join(j->tid,NULL));
    requeue(fd,j->slot,map,1);
    j->active=0;
}
int main(int argc,char **argv) {
    struct rlimit limit={0,0};
    CHECK(!setrlimit(RLIMIT_CORE,&limit) && getuid()!=0);
    if (argc==2 && !strcmp(argv[1],"crop")) { verify_crop(TOP); return 0; }
    CHECK(argc==4);
    int mode=number(argv[1]),frames=number(argv[2]),early=(mode==EARLY || mode==FAST || (mode>=STAGED && mode!=SERIAL_P));
    int split=mode>=LATE;
    int overlap=mode>=OVERLAP,cache=(mode>=CACHE && mode<=UPPER) || mode==MEMO;
    int inter=mode==INTER || mode==SERIAL_P;
    int fast=(mode>=FAST && mode<=UPPER) || inter,staged=fast && mode>=STAGED;
    if (mode==INTER) {
        const char *g=getenv("RM10_GATE_FD");
        CHECK(g && (gate=number(g))>2 && fcntl(gate,F_GETFD)>=0);
    }
    CHECK(mode<=SERIAL_P && frames>0 && frames<=2000);
    struct stat st;
    wire=number(argv[3]);
    CHECK(wire>2 && !fstat(wire,&st) && S_ISFIFO(st.st_mode));
    CHECK(signal(SIGPIPE,SIG_IGN)!=SIG_ERR);
    struct utsname u;
    CHECK(!uname(&u) && !strcmp(u.release,"6.12.69-rm10-slice1"));
    CHECK(setting("RM10_DUMMY_FD")==early && setting("RM10_LOW_FD")==early);
    CHECK(setting("RM10_WAIT_FD")==early*LINE);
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
    unsigned char *map[BUFS], *tmp=NULL, *out=malloc(FULL);
    size_t sizes[BUFS];
    CHECK(out); memset(out,0,FULL);
    Encoder *hi=ve_create(W,split?TOP:H,265,split?TOP*LAB_RATE/H:LAB_RATE,(mode && !inter)?1:60);
    CHECK(hi);
    struct pair_job job={.overlap=overlap,.inter=inter,.fence=-1};
    if (overlap) CHECK(!sem_init(&job.verified,0,0));
    MppBufferGroup group=NULL;
    MppBuffer staging=NULL;
    const int size=W*TOP*3/2;
    if (split) {
        job.lo=cropped_gop(TOP,inter?60:1);
        if (inter) { protect_edge(hi,TOP-EDGE); protect_edge(job.lo,0); }
        job.upper=malloc(FULL); job.lower=malloc(FULL); job.joined=(fast||overlap)?NULL:malloc(FULL);
        if (staged) {
            // The default uncached DRM mapping is very slow to read back.
            // Allocate once and keep the same MPP buffer for the whole session.
            MppBufferGroup cached=NULL;
            CHECK(!mpp_buffer_group_get_internal(&cached,MPP_BUFFER_TYPE_DRM|MPP_BUFFER_FLAGS_CACHABLE));
            CHECK(!mpp_buffer_get(cached,&staging,size));
            mpp_buffer_put(hi->buffer);
            mpp_buffer_group_put(hi->group);
            hi->buffer=staging;
            hi->group=cached;
            tmp=mpp_buffer_get_ptr(staging);
        } else if (fast) {
            // Only the completed prefix is copied. Never hand the active CIF
            // slot to a device, even with a crop, before the write fence.
            CHECK(!mpp_buffer_group_get_internal(&group,MPP_BUFFER_TYPE_DRM|MPP_BUFFER_FLAGS_CACHABLE));
            CHECK(!mpp_buffer_get(group,&staging,size));
            tmp=mpp_buffer_get_ptr(staging);
        } else tmp=malloc(size);
        CHECK(tmp && job.upper && job.lower && (fast || overlap || job.joined));
    }
    int dma[BUFS];
    for (int i=0;i<BUFS;i++) {
        buf.index=i;
        CHECK(!ioctl(fd,VIDIOC_QUERYBUF,&buf) && plane.length>=FULL);
        struct v4l2_exportbuffer ex={.type=type,.index=i,.flags=O_CLOEXEC|O_RDWR};
        CHECK(!ioctl(fd,VIDIOC_EXPBUF,&ex));
        dma[i]=ex.fd;
        sizes[i]=plane.length;
        map[i]=mmap(NULL,plane.length,PROT_READ|PROT_WRITE,MAP_SHARED,fd,plane.m.mem_offset);
        CHECK(map[i]!=MAP_FAILED);
        requeue(fd,i,map,split);
    }
    CHECK(!ioctl(fd,VIDIOC_STREAMON,&type));
    unsigned prev=0;
    int64_t sent=0;
    for (int i=0;i<frames;i++) {
        wait_readable(fd);
        CHECK(!ioctl(fd,VIDIOC_DQBUF,&buf));
        int64_t dq=ns(),sof=1000000000LL*buf.timestamp.tv_sec+buf.timestamp.tv_usec*1000LL;
        CHECK(buf.index<BUFS && !plane.data_offset && plane.bytesused>=FULL &&
              !(buf.flags&V4L2_BUF_FLAG_ERROR) && sof>0 && sof<=dq);
        unsigned seq=buf.sequence,slot=buf.index;
        CHECK(!i || seq>prev);
        prev=seq;
        int64_t start=0,top_done=0,fe=0;
        if (split) {
            int fence=-1;
            if (early) {
                memcpy(&fence,buf.timecode.userbits,sizeof(fence));
                CHECK(fence!=fd);
                fence_time(fence,0);
            }
            // Compare only private memory with the completed upper rows.
            // Periodic refresh makes both encoders advance on a static source.
            int use_top=0, use_bottom=0, n=0;
            if (cache && i%60) {
                if (fast) CHECK(!mpp_buffer_sync_ro_begin(staging));
                use_top=same(tmp,map[slot],TOP);
                if (fast) CHECK(!mpp_buffer_sync_ro_end(staging));
            }
            if (!use_top) {
                if (fast) CHECK(!mpp_buffer_sync_begin(staging));
                snapshot(tmp,map[slot],0,TOP);
                if (fast) CHECK(!mpp_buffer_sync_end(staging));
                if (mode==INTER) {
                    if (!i) {
                        struct rm10_band bad={fence,(slot+1)%BUFS,TOP};
                        CHECK(ioctl(gate,RM10_ARM,&bad)<0 && errno==ESTALE);
                    }
                    permit(RM10_ARM,fence,slot,TOP);
                }
                start=ns();
                int imported=0;
                n=(fast && !staged)?
                    ve_frame_dma(hi,NULL,size,out,FULL,1,mpp_buffer_get_fd(staging),&imported)
                    :ve_frame(hi,tmp,size,out,FULL,!inter);
                CHECK(!fast || staged || imported);
                top_done=ns();
                if (mode==INTER) permit(RM10_DONE,fence,slot,TOP);
                CHECK(n>0);
            }
            if (early) {
                wait_readable(fence);
                fe=fence_time(fence,1);
                CHECK(fe>=sof);
                if (mode!=INTER) CHECK(!close(fence));
            }
            // No byte is released to a client until both planes compare equal.
            if (fast && !overlap) CHECK(!mpp_buffer_sync_ro_begin(staging));
            if (!overlap) CHECK(!marked(tmp,TOP) && same(tmp,map[slot],TOP));
            if (fast && !overlap) CHECK(!mpp_buffer_sync_ro_end(staging));
            // Both slots are owned by this process, have passed their FE,
            // and are read-only here. No hash collision or stale UV reuse.
            if ((mode==QUIET || mode==CACHE) && i%60) {
                CHECK(job.active && job.slot!=(int)slot);
                const uint8_t *a=map[slot], *b=map[job.slot];
                use_bottom=!memcmp(a+W*TOP,b+W*TOP,W*(H-TOP)) &&
                    !memcmp(a+UV+W*TOP/2,b+UV+W*TOP/2,W*(H-TOP)/2);
            }
            drain(&job,fd,map);
            if (wire<0) {
                if (mode==INTER) close(fence);
                break;
            }
            job.poc=i%60;
            job.fence=mode==INTER?fence:-1;
            if (!use_top) {
                uint8_t *swap=job.upper; job.upper=out; out=swap;
                job.n=n;
            }
            job.reuse=use_bottom;
            job.skip=mode==QUIET && use_top && use_bottom && sof-sent<250000000;
            if (!job.skip) sent=sof;
            if (cache) printf("c %u %d %d %d\n",seq,use_top,use_bottom,job.skip);
            job.seq=seq; job.sof=sof; job.fd=dma[slot]; job.slot=slot;
            CHECK(!pthread_create(&job.tid,NULL,encode_lower,&job));
            job.active=1;
            if (overlap) {
                // The lower DMA read and CPU validation can run concurrently
                // after FE. The sender is blocked until validation succeeds.
                if (fast) CHECK(!mpp_buffer_sync_ro_begin(staging));
                CHECK(!marked(tmp,TOP) && same(tmp,map[slot],TOP));
                if (fast) CHECK(!mpp_buffer_sync_ro_end(staging));
                CHECK(!sem_post(&job.verified));
            }
        } else {
            int imported=0;
            start=ns();
            int n=ve_frame_dma(hi,NULL,FULL,out,FULL,mode==IDR,dma[slot],&imported);
            int64_t end=ns();
            CHECK(imported && n>6);
            int key=!memcmp(out,sc,4) && out[4]==64;
            CHECK((mode==NORMAL && i) || key);
            requeue(fd,slot,map,0);
            publish(seq,sof,end,out,n,key,NULL);
            if (wire<0) break;
        }
        printf("t %u %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 "\n",
               seq,sof,dq,start,top_done,fe);
    }
    drain(&job,fd,map);
    CHECK(!ioctl(fd,VIDIOC_STREAMOFF,&type));
    for (int i=0;i<BUFS;i++) {
        CHECK(!close(dma[i]));
        CHECK(!munmap(map[i],sizes[i]));
    }
    if (overlap) CHECK(!sem_destroy(&job.verified));
    close(fd); ve_free(hi); ve_free(job.lo);
    free(job.upper); free(job.lower); free(job.joined); free(out);
    if (fast && !staged) { mpp_buffer_put(staging); mpp_buffer_group_put(group); }
    if (!fast) free(tmp);
    puts("done");
    return 0;
}
