// SPDX-License-Identifier: GPL-2.0
// Unprivileged camera loop. The owning lab supervisor qualifies the
// bridge before this process and rechecks it after STREAMOFF.
#pragma once
#include "queue.h"
#include "desktop.h"
typedef struct {
    int fd;
    unsigned count,size[SLOTS4],last,skip,seen;
    int desktop;
    uint64_t prev;
    atomic_int stop;
    Queue4 q;
} Feed4;
static void *pump4(void *arg){
    Feed4 *f=arg;
    while(!atomic_load(&f->stop)){
        struct pollfd p={.fd=f->fd,.events=POLLIN};
        int rc=poll(&p,1,500);
        if(rc<0 && errno==EINTR)continue;
        if(rc<=0)break;
        struct v4l2_plane pl={0};
        struct v4l2_buffer b={.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
            .memory=V4L2_MEMORY_MMAP,.length=1,.m.planes=&pl};
        if(ioctl(f->fd,VIDIOC_DQBUF,&b)){
            if(errno==EAGAIN || errno==EINTR)continue;
            break;
        }
        if(b.index>=f->count || b.flags&V4L2_BUF_FLAG_ERROR || pl.data_offset ||
           pl.bytesused<3*FP4 || pl.bytesused>f->size[b.index])break;
        // Validate every dequeued slot, before the latest-frame queue can
        // intentionally skip superseded frames on an overloaded encoder.
        if(session_mode && f->seen>=8 && b.sequence!=f->last+1)break;
        if(f->seen && b.sequence!=f->last+1)f->skip++;
        f->last=b.sequence;
        f->seen++;
        uint64_t stamp=b.timestamp.tv_sec*1000000ull+b.timestamp.tv_usec;
        if(!stamp || stamp>au_clock())break;
        if(session_mode && f->seen>8 && !cadence4(f->prev,stamp,0))break;
        if(f->desktop && !cadence4(f->prev,stamp,f->skip))break;
        f->prev=stamp;
        unsigned mask=publish4(&f->q,(Slot4){(int)b.index,b.sequence,stamp});
        while(mask){
            unsigned idx=__builtin_ctz(mask);
            mask &= mask-1;
            struct v4l2_plane fresh={0};
            struct v4l2_buffer r={.index=idx,.type=b.type,.memory=b.memory,.length=1,.m.planes=&fresh};
            if(ioctl(f->fd,VIDIOC_QBUF,&r))goto done;
        }
    }
done:
    close4(&f->q);
    return NULL;
}
static int camera4(int native,int desktop){
    Qualify4 proof={0};
    unsigned unmarked=0;
    int fd=open("/dev/video0",O_RDWR|O_CLOEXEC|O_NONBLOCK);
    CHECK4(fd>=0);
    enum v4l2_buf_type type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    struct v4l2_format f={.type=type};
    struct v4l2_pix_format_mplane *p=&f.fmt.pix_mp;
    p->width=FW4;p->height=FH4;p->field=V4L2_FIELD_NONE;
    p->pixelformat=V4L2_PIX_FMT_RGB24;p->num_planes=1;
    CHECK4(!ioctl(fd,VIDIOC_S_FMT,&f) && p->width==FW4 && p->height==FH4 &&
        p->num_planes==1 && p->pixelformat==V4L2_PIX_FMT_RGB24 &&
        p->plane_fmt[0].bytesperline==3*FW4 && p->plane_fmt[0].sizeimage>=3*FP4);
    if(direct4)rgb_config4(p->plane_fmt[0].bytesperline);
    RgbSlot4 imported[SLOTS4]={0};
    struct v4l2_requestbuffers req={.type=type,.memory=V4L2_MEMORY_MMAP,.count=SLOTS4};
    CHECK4(!ioctl(fd,VIDIOC_REQBUFS,&req) && req.count>=5 && req.count<=SLOTS4);
    uint8_t *buf[SLOTS4];
    Feed4 feed={.desktop=desktop,.fd=fd,.count=req.count,.q=QUEUE4_INIT};
    for(unsigned i=0;i<req.count;i++){
        struct v4l2_plane pl={0};
        struct v4l2_buffer b={.type=type,.memory=req.memory,.index=i,.length=1,.m.planes=&pl};
        CHECK4(!ioctl(fd,VIDIOC_QUERYBUF,&b) && pl.length>=3*FP4);
        feed.size[i]=pl.length;
        if(direct4)imported[i]=rgb_export4(fd,i,pl.length);
        buf[i]=mmap(NULL,pl.length,PROT_READ|PROT_WRITE,MAP_SHARED,fd,pl.m.mem_offset);
        CHECK4(buf[i]!=MAP_FAILED && !ioctl(fd,VIDIOC_QBUF,&b));
    }
    CHECK4(!ioctl(fd,VIDIOC_STREAMON,&type));
    unsigned verified=0,streak=0,corrupt=0,obscured=0;
    int success=1;
    uint64_t until=au_clock()+(native?15000000:7000000);
    pthread_t pump;
    CHECK4(!pthread_create(&pump,NULL,pump4,&feed));
    Slot4 slot;
    while(session_mode || au_clock()<until){
        if(native){
            struct stat st;
            if(!au_recent(&st) || st.st_ino!=session4 || !au_demand())break;
        }
        if(!take4(&feed.q,&slot)){success=0;break;}
        if(direct4)rgb_sync4(&imported[slot.index],0);
        if(session_mode){
            // This path accepts arbitrary HDMI desktops. Do not examine
            // content for calibration. A desktop cannot prove pixel phase.
            // Allow startup jitter before qualification, never mid-stream.
            if(++verified>=12){
                process_rgb4(buf[slot.index],slot.stamp,imported[slot.index].mpp);
                unmarked++;
            }
        }else if(desktop && armed4(&proof)){
            // Pixel phase is no longer observable on arbitrary content.
            // Check buffer sizes, sequence, cadence and session ownership.
            process4(buf[slot.index],slot.stamp,1,0);
            unmarked++;
        }else if(slot.sequence>=4){
            uint64_t t=au_clock();
            Marker mark=markers(buf[slot.index]);
            int valid=mark.ok || (!direct4 && !desktop && native && geometry4(mark));
            if(desktop && observe4(&proof,mark.ok,mark.counter,slot.stamp))
                fputs("desktop-qualified\n",stderr);
            if(!verified || verified%90==0 || !valid)
                fprintf(stderr,"inline frame=%u left=%d right=%d phase=%d bad=%d geometry_only=%d offset=%d wait=%llu check=%llu\n",
                        slot.sequence,mark.left,mark.right,mark.phase,mark.bad,geometry4(mark),mark.mid,
                        (unsigned long long)(t-slot.stamp),(unsigned long long)(au_clock()-t));
            if(valid){
                verified++;
                obscured+=!mark.ok;
                if(!desktop && ++streak>4){
                    if(direct4)process_rgb4(buf[slot.index],slot.stamp,imported[slot.index].mpp);
                    else process4(buf[slot.index],slot.stamp,native,0);
                }
            }else{
                // Never transmit a failed buffer. A single corrupted frame
                // resets the qualification window. Persistent failure stops.
                streak=0;
                if(++corrupt>=3)success=0;
            }
        }
        if(direct4)rgb_sync4(&imported[slot.index],1);
        release4(&feed.q,slot.index);
        if(!success)break;
    }
    atomic_store(&feed.stop,1);
    CHECK4(!pthread_join(pump,NULL));
    CHECK4(!ioctl(fd,VIDIOC_STREAMOFF,&type));
    if(direct4){
        CHECK4(rgb_imports4==req.count && rgb_completions4==frames);
        fprintf(stderr,"rgb-dma slots=%u completed=%u\n",rgb_imports4,rgb_completions4);
        for(unsigned i=0;i<req.count;i++)rgb_release4(&imported[i]);
    }
    for(unsigned i=0;i<req.count;i++)munmap(buf[i],feed.size[i]);
    close(fd);
    fprintf(stderr,"seen=%u sequence_gaps=%u dropped=%u verified=%u obscured=%u rejected=%u\n",
            feed.seen,feed.skip,feed.q.dropped,verified,obscured,corrupt);
    if(desktop){
        fprintf(stderr,"frames_after_qualification=%u\n",unmarked);
        if(!unmarked)success=0;
    }
    return success;
}
