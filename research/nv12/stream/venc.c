// Single-frame-in/single-access-unit-out adapter for Rackside's Rockchip MPP.
// Match the Direct AVC rate control and Baseline profile. Use HEVC Main for H.265.
#include <rk_mpi.h>
#include <rk_venc_cfg.h>
#include <mpp_buffer.h>
#include <mpp_frame.h>
#include <mpp_packet.h>
#include <stdint.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#if defined(VE_LAB_REFRESH) || defined(VE_LAB_INTER)
#include <mpp_meta.h>
#endif
#ifdef VE_LAB_REFRESH
#ifndef VE_LAB_TIMING
#error "Intra refresh fixture is for measured lab builds only"
#endif
#endif
#ifdef VE_LAB_TIMING
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

// Exclusive to the lab capture build. A pre-created private tmpfs file enables
// numeric timestamps. No packet, size, DMA address or frame hash is recorded.
static uint64_t ve_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec*1000000 + t.tv_nsec/1000;
}

static int ve_trace_open(void) {
    struct stat st;
    int fd=open("/dev/shm/rm10-ve.trace", O_WRONLY|O_APPEND|O_NONBLOCK|O_NOFOLLOW|O_CLOEXEC);
    if (fd<0) return -1;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid()
            && (st.st_mode&0777)==0600 && st.st_nlink==1 && st.st_size < (10<<20))
        return fd;
    close(fd);
    return -1;
}
#endif

typedef struct {
    MppCtx ctx;
    MppApi *api;
    MppEncCfg cfg;
    MppBufferGroup group;
    MppBuffer buffer;
    int w, h, ready, parts;
#ifdef VE_FIXED_DMA
    struct VeFixed *fixed;
#ifdef VE_ISP_SCHEDULE
    // One outstanding job per encoder. Read the submit pair only after
    // ve_join's semaphore handoff. All other fields belong to the reader.
    uint64_t put_ns,returned_ns,first_ns,callback_ns,final_ns;
#endif
#endif
#ifdef VE_LAB_BAND
    int source_y;
    int source_stride_h;
#endif
    int64_t index;
#ifdef VE_DIRECT_AU
    // Synchronous callback. A nonzero result means no legacy output is needed.
    int (*on_au)(void *opaque,const void *bytes,size_t len);
    int (*on_split)(void *opaque,const void *bytes,size_t len,int first,int last);
    void *au_context;
#endif
#ifdef VE_LAB_TIMING
    int trace;
#endif
#if defined(VE_LAB_REFRESH) || defined(VE_LAB_INTER)
    MppEncROIRegion region;
    MppEncROICfg roi;
#endif
} Encoder;

#ifdef VE_FIXED_DMA
static void ve_unpin(Encoder *v);
#endif
void ve_free(Encoder *v) {
    if (!v) return;
#ifdef VE_FIXED_DMA
    ve_unpin(v);
#endif
    if (v->ready) v->api->reset(v->ctx);
    if (v->ctx) mpp_destroy(v->ctx);
    if (v->cfg) mpp_enc_cfg_deinit(v->cfg);
    if (v->buffer) mpp_buffer_put(v->buffer);
    if (v->group) mpp_buffer_group_put(v->group);
#ifdef VE_LAB_TIMING
    if (v->trace>=0) close(v->trace);
#endif
    free(v);
}

#define TRY(call) do { int err = (call); if (err) { \
    fprintf(stderr,"MPP failed: %s (%d)\n",#call,err); goto fail; } } while(0)
#define SET(key, value) TRY(mpp_enc_cfg_set_s32(v->cfg,key,value))

// Only the Moonlight capture variant opts into higher HEVC rates.
#ifndef VE_HEVC_MAX_KBPS
#define VE_HEVC_MAX_KBPS 20000
#endif

#ifdef VE_ADAPTIVE
static unsigned ve_text_boost=9;
#endif

// Explicit opt-in only. 6.1 without the VEPU511 fix cannot poll slice IRQs.
Encoder *ve_create_parts(int w, int h, int codec, int kbps, int gop, int rows) {
    if (rows && (codec != 265 || rows < ((h+31)/32+1)/2 || rows >= (h+31)/32))
        return NULL;
    if (w < 128 || w > 3840 || h < 128 || h > 2160 || w%16 || h%2 ||
        (codec!=264 && codec!=265) || kbps<25 ||
        kbps>(codec==265 ? VE_HEVC_MAX_KBPS : 20000) || gop<0 || gop>600) return NULL;
    Encoder *v = calloc(1,sizeof(*v));
    if (!v) return NULL;
#ifdef VE_LAB_TIMING
    v->trace=ve_trace_open();
#endif
#ifdef VE_LAB_REFRESH
    // Stress the transport on an idle *real* HDMI source. Request intra
    // blocks in the upper slice. This neither writes to DMA nor injects HID.
    // Keep the region and cfg alive until MPP is destroyed.
    if (v->trace >= 0 && w == 2304 && h == 1440 && codec == 265) {
        v->region=(MppEncROIRegion){.w=2304,.h=704,.intra=1,.quality=18,.abs_qp_en=1};
        v->roi=(MppEncROICfg){.number=1,.regions=&v->region};
    }
#endif
    v->w=w; v->h=h;
    MppCodingType type = codec==264 ? MPP_VIDEO_CodingAVC : MPP_VIDEO_CodingHEVC;
    int rate = kbps*1000, fps = w==3440 && h==1440 && codec==265 ? 40 :
        (w<=2560 && h<=1440 && codec==265) || h<=1080 ? 60 : 30;
    MppPollType timeout = (MppPollType)2000;
    MppEncHeaderMode header = MPP_ENC_HEADER_MODE_EACH_IDR;
    TRY(mpp_check_support_format(MPP_CTX_ENC,type));
    TRY(mpp_create(&v->ctx,&v->api));
    TRY(v->api->control(v->ctx,MPP_SET_OUTPUT_TIMEOUT,&timeout));
    TRY(mpp_init(v->ctx,MPP_CTX_ENC,type));
    v->ready=1;
    TRY(mpp_enc_cfg_init(&v->cfg));
    TRY(v->api->control(v->ctx,MPP_ENC_GET_CFG,v->cfg));
    SET("prep:width", w); SET("prep:height", h);
    SET("prep:hor_stride", w); SET("prep:ver_stride", h);
    SET("prep:format", MPP_FMT_YUV420SP);
#ifdef VE_HEVC_FULL_RANGE
    // HEVC video_full_range_flag describes existing NV12 levels. It does
    // not expand studio-range samples. Leave off until input is measured.
    if (codec == 265) SET("prep:range", MPP_FRAME_RANGE_JPEG);
#endif
    SET("rc:mode", MPP_ENC_RC_MODE_VBR);
    SET("rc:bps_target", rate); SET("rc:bps_max", rate/16*17); SET("rc:bps_min", rate/16);
    SET("rc:fps_in_flex", 0); SET("rc:fps_in_num", fps); SET("rc:fps_in_denom", 1);
    SET("rc:fps_out_flex", 0); SET("rc:fps_out_num", fps); SET("rc:fps_out_denom", 1);
    SET("rc:gop", gop);
    SET("codec:type", type);
#if defined(VE_ADAPTIVE)
    if (codec==265 && rows==23) {
        SET("h265:cb_qp_offset", -(int)ve_text_boost);
        SET("h265:cr_qp_offset", -(int)ve_text_boost);
    }
#elif defined(VE_HEVC_TEXT)
    // Tested on the RM10 two-slice desktop path. Spend more bits on Cb/Cr
    // without raising keyframe quality for the entire picture.
    if (codec==265 && w==2304 && h==1440 && rows==23 && kbps==60000) {
        SET("h265:cb_qp_offset", -9);
        SET("h265:cr_qp_offset", -9);
    }
#endif
    if (rows) {
        SET("rc:max_reenc_times", 0);
        SET("split:mode", MPP_ENC_SPLIT_BY_CTU);
        SET("split:arg", ((w+31)/32)*rows);
        SET("split:out", MPP_ENC_SPLIT_OUT_LOWDELAY);
        v->parts=1;
    }
    if (codec==264) {
        SET("h264:profile", 66); SET("h264:level", h>1080?51:41);
        SET("h264:cabac_en", 0); SET("h264:trans8x8", 0);
    }
    TRY(v->api->control(v->ctx,MPP_ENC_SET_CFG,v->cfg));
    TRY(v->api->control(v->ctx,MPP_ENC_SET_HEADER_MODE,&header));
    TRY(mpp_buffer_group_get_internal(&v->group,MPP_BUFFER_TYPE_DRM));
    size_t alloc = (size_t)((w+63)&~63)*((h+63)&~63)*3/2;
    TRY(mpp_buffer_get(v->group,&v->buffer,alloc));
    return v;
fail:
    ve_free(v);
    return NULL;
}

Encoder *ve_create(int w, int h, int codec, int kbps, int gop) {
    return ve_create_parts(w,h,codec,kbps,gop,0);
}

// The callback observes a stable prefix of out. It never owns MPP memory.
// Hold the imported DMA buffer through EOI, including while sending the prefix.
// On Rockchip MPP, encode_put_frame waits for the input task to return.
// Drain slice notifications in parallel instead of sitting on that barrier.
typedef struct {
    Encoder *v;
    MppFrame f;
    int result;
#ifdef VE_LAB_TIMING
    uint64_t in, out;
#endif
} VeSubmit;
#ifdef VE_ISP_SCHEDULE
#include <time.h>
static inline uint64_t ve_clock_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t)) abort();
    return (uint64_t)t.tv_sec*1000000000ULL+t.tv_nsec;
}
#endif
static void *ve_submit(void *arg) {
    VeSubmit *s=arg;
#ifdef VE_LAB_TIMING
    s->in=ve_us();
#endif
#ifdef VE_ISP_SCHEDULE
    s->v->put_ns=ve_clock_ns();
#endif
    s->result=s->v->api->encode_put_frame(s->v->ctx,s->f);
#ifdef VE_ISP_SCHEDULE
    s->v->returned_ns=ve_clock_ns();
#endif
#ifdef VE_LAB_TIMING
    s->out=ve_us();
#endif
    return NULL;
}

#ifdef VE_FIXED_DMA
// Only a dedicated ISP session owns the same exported fd for its entire life.
// A single outstanding submit preserves MPP's put/drain ordering across slices.
#include <semaphore.h>
#include <errno.h>
struct VeFixed {
    int fd;
    size_t size;
    MppBuffer input;
    pthread_t thread;
    sem_t ready, done;
    VeSubmit *job;
};
static int ve_wait(sem_t *sem) {
    int r;
    do r=sem_wait(sem); while (r && errno==EINTR);
    return r;
}
static void *ve_worker(void *arg) {
    struct VeFixed *s=arg;
    while (!ve_wait(&s->ready) && s->job) {
        ve_submit(s->job);
        if (sem_post(&s->done)) abort();
    }
    return NULL;
}
static int ve_pin(Encoder *v,int fd,size_t size) {
    if (!v || !v->parts || v->fixed || v->index || fd<0) return -1;
    struct VeFixed *s=calloc(1,sizeof(*s));
    if (!s) return -1;
    s->fd=fd;
    s->size=size;
    MppBufferInfo info={0};
    info.type=MPP_BUFFER_TYPE_EXT_DMA;
    info.fd=fd;
    info.size=size;
    if (mpp_buffer_import(&s->input,&info)!=MPP_OK || !s->input) goto fail;
    if (sem_init(&s->ready,0,0)) goto buffer;
    if (sem_init(&s->done,0,0)) goto ready;
    if (pthread_create(&s->thread,NULL,ve_worker,s)) goto done;
    v->fixed=s;
    // No staging allocation is needed once the exported ISP allocation is pinned.
    if (v->buffer) { mpp_buffer_put(v->buffer); v->buffer=NULL; }
    if (v->group) { mpp_buffer_group_put(v->group); v->group=NULL; }
    return 0;
done:
    sem_destroy(&s->done);
ready:
    sem_destroy(&s->ready);
buffer:
    mpp_buffer_put(s->input);
fail:
    free(s);
    return -1;
}
static void ve_unpin(Encoder *v) {
    struct VeFixed *s=v->fixed;
    if (!s) return;
    s->job=NULL;
    if (sem_post(&s->ready) || pthread_join(s->thread,NULL)) abort();
    sem_destroy(&s->done);
    sem_destroy(&s->ready);
    mpp_buffer_put(s->input);
    free(s);
    v->fixed=NULL;
}
#endif

static int ve_start(Encoder *v,pthread_t *thread,VeSubmit *job) {
#ifdef VE_FIXED_DMA
    if (v->fixed) {
        v->fixed->job=job;
        return sem_post(&v->fixed->ready);
    }
#else
    (void)v;
#endif
    return pthread_create(thread,NULL,ve_submit,job);
}

static void ve_join(Encoder *v,pthread_t *thread) {
#ifdef VE_FIXED_DMA
    if (v->fixed) {
        if (ve_wait(&v->fixed->done)) abort();
        return;
    }
#else
    (void)v;
#endif
    pthread_join(*thread,NULL);
}

typedef void (*VePrefix)(void *opaque, const void *data, size_t length);
int ve_frame_parts(Encoder *v, const void *src, size_t len, void *out, size_t cap, int key,
                   int fd, int *imported, VePrefix prefix, void *opaque) {
    MppFrame f = NULL;
    pthread_t producer;
    VeSubmit submit={.v=v,.result=-1};
#ifdef VE_LAB_TIMING
    uint64_t begin=ve_us(), first=0, callback=0, final=0, drained=0;
#endif
    int running=0;
    MppPacket p = NULL;
    MppBuffer dma = NULL;
    if (!v) return -1;
    int stride_h=v->h;
#ifdef VE_LAB_BAND
    stride_h=v->source_stride_h ? v->source_stride_h : stride_h+v->source_y;
#endif
    if (len != (size_t)v->w*stride_h*3/2) return -1;
    *imported = 0;
#ifdef VE_FIXED_DMA
    if (v->fixed) {
        if (src || v->fixed->fd != fd || v->fixed->size != len) return -1;
        if (mpp_buffer_inc_ref(v->fixed->input) != MPP_OK) return -1;
        dma=v->fixed->input;
    } else
#endif
    if (fd >= 0) {
        MppBufferInfo info = {0};
        info.type = MPP_BUFFER_TYPE_EXT_DMA;
        info.fd = fd;
        info.size = len;
        if (mpp_buffer_import(&dma, &info) != MPP_OK) dma = NULL;
    }
    if (dma) {
        *imported = 1;
    } else {
        if (!src || stride_h!=v->h) return -1;
        void *mapped = mpp_buffer_get_ptr(v->buffer);
        if (!mapped) return -1;
#ifdef VE_LAB_STAGED
        // Private input already populated and sync_end'ed by picture-probe.
        if (src != mapped)
#endif
        {
            TRY(mpp_buffer_sync_begin(v->buffer));
            memcpy(mapped,src,len);
            TRY(mpp_buffer_sync_end(v->buffer));
        }
    }
    if (key || !v->index) TRY(v->api->control(v->ctx,MPP_ENC_SET_IDR_FRAME,NULL));
    TRY(mpp_frame_init(&f));
    mpp_frame_set_width(f,v->w);
    mpp_frame_set_height(f,v->h);
    mpp_frame_set_hor_stride(f,v->w);
    mpp_frame_set_ver_stride(f,stride_h);
#ifdef VE_LAB_BAND
    if (v->source_y) mpp_frame_set_offset_y(f,v->source_y);
#endif
    mpp_frame_set_fmt(f,MPP_FMT_YUV420SP);
    mpp_frame_set_pts(f,v->index);
    mpp_frame_set_buffer(f,dma ? dma : v->buffer);
#if defined(VE_LAB_REFRESH) || defined(VE_LAB_INTER)
    if (v->roi.number) {
        MppMeta meta=mpp_frame_get_meta(f);
        if (!meta) goto fail;
        TRY(mpp_meta_set_ptr(meta,KEY_ROI_DATA,&v->roi));
    }
#endif
    if (v->parts) {
#ifdef VE_ISP_SCHEDULE
        v->first_ns=v->callback_ns=v->final_ns=0;
#endif
        submit.f=f;
        TRY(ve_start(v,&producer,&submit));
        running=1;
    } else {
#ifdef VE_LAB_TIMING
        submit.in=ve_us();
#endif
        TRY(v->api->encode_put_frame(v->ctx,f));
#ifdef VE_LAB_TIMING
        submit.out=ve_us();
#endif
        mpp_frame_deinit(&f);
    }
    size_t n=0;
    for (int i=0;;i++) {
        TRY(v->api->encode_get_packet(v->ctx,&p));
        if (!p || mpp_packet_get_pts(p)!=v->index) goto fail;
        int part=mpp_packet_is_partition(p);
        if ((!!part)!=v->parts || (part && (!!mpp_packet_is_soi(p))!=(i==0))) goto fail;
        int last=!part || mpp_packet_is_eoi(p);
        size_t count=mpp_packet_get_length(p);
        const void *pos=mpp_packet_get_pos(p);
        if (!pos || !count || count>cap-n || (i && !last)) goto fail;
#ifdef VE_DIRECT_AU
        if ((!part && v->on_au && v->on_au(v->au_context,pos,count)) ||
            (part && v->on_split && v->on_split(v->au_context,pos,count,i==0,last))) {
            // Direct sink consumed the borrowed packet before MPP releases it.
        } else
#endif
        memcpy((uint8_t *)out+n,pos,count);
        n+=count;
        mpp_packet_deinit(&p);
        if (last) {
#ifdef VE_ISP_SCHEDULE
            v->final_ns=ve_clock_ns();
#endif
#ifdef VE_LAB_TIMING
            final=ve_us();
#endif
            break;
        }
#ifdef VE_LAB_TIMING
        first=ve_us();
#endif
#ifdef VE_ISP_SCHEDULE
        v->first_ns=ve_clock_ns();
#endif
        if (prefix) prefix(opaque,out,n);
#ifdef VE_ISP_SCHEDULE
        v->callback_ns=ve_clock_ns();
#endif
#ifdef VE_LAB_TIMING
        callback=ve_us();
#endif
    }
    if (running) {
        ve_join(v,&producer);
        running=0;
        if (submit.result) goto fail;
        mpp_frame_deinit(&f);
    }
#ifdef VE_LAB_TIMING
    drained=ve_us();
#endif
    if (dma) mpp_buffer_put(dma);
#ifdef VE_LAB_TIMING
    if (v->trace>=0) {
        uint64_t end=ve_us();
        char row[256];
        int bytes=snprintf(row,sizeof(row),"%d %lu %lu %lu %lu %lu %lu %lu %lu\n",
            v->parts,(unsigned long)begin,(unsigned long)submit.in,(unsigned long)submit.out,
            (unsigned long)first,(unsigned long)callback,(unsigned long)final,
            (unsigned long)drained,(unsigned long)end);
        struct stat st;
        if (bytes<=0 || bytes>=(int)sizeof(row) || fstat(v->trace,&st)
                || st.st_size+bytes>(10<<20) || write(v->trace,row,bytes)!=bytes) {
            close(v->trace);
            v->trace=-1;
        }
    }
#endif
    v->index++;
    return (int)n;
fail:
    if (running) ve_join(v,&producer);
    if (p) mpp_packet_deinit(&p);
    if (dma) mpp_buffer_put(dma);
    if (f) mpp_frame_deinit(&f);
    return -1;
}

int ve_frame_dma(Encoder *v, const void *src, size_t len, void *out, size_t cap, int key,
                 int fd, int *imported) {
    return ve_frame_parts(v,src,len,out,cap,key,fd,imported,NULL,NULL);
}

int ve_frame(Encoder *v, const void *src, size_t len, void *out, size_t cap, int key) {
    int imported;
    return ve_frame_dma(v,src,len,out,cap,key,-1,&imported);
}
