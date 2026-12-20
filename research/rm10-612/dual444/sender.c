// SPDX-License-Identifier: GPL-2.0
// Run as kvmd. No I2C, EDID, credentials or privileged control in the encoder.
#define _GNU_SOURCE
#define VE_HEVC_MAX_KBPS 60000
#define VE_LAB_STAGED 1
#include "../../nv12/stream/venc.c"
#include "../../../src/moonlight/direct-au.h"
#include "wire.h"
#include "markers.h"
#include <stdatomic.h>
#include <sys/resource.h>
#include <sys/random.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/videodev2.h>
#define CHECK4(x) do{if(!(x)){fprintf(stderr,"check %d errno=%d\n",__LINE__,errno);exit(2);}}while(0)
#if defined(CHROMA_NPU) && defined(RM10_ASYNC444)
#error "Choose a single RGB detail implementation"
#endif
#ifdef CHROMA_NPU
#include "chroma/client.h"
#endif
#if defined(CHROMA_NPU) || defined(RM10_ASYNC444)
#define ASYNC444
#include "chroma/async.h"
#ifdef RM10_ASYNC444
#include "chroma/solid.h"
#endif
#endif
typedef struct {
#ifdef RM10_ASYNC444
    Solid15 patterns;
    int compact, mapped;
#endif
#ifdef ASYNC444
    const uint8_t *pinned;
    int slot,fd,use_npu;
#endif
    uint8_t data[FN4], output[FP4*2];
    int bytes;
} Detail4;
static Detail4 a,b,*cache=&a,*next=&b;
static uint8_t raw[3*FP4], au[2*FP4+SEI_LIMIT];
static Encoder *main_enc,*detail_enc;
#include "rgb-input.h"
#ifdef RM10_OVERLAP444
#if !defined(RM10_ASYNC444) || defined(CHROMA_BENCH)
#error "Overlap requires the inline async RGB sender"
#endif
#include "visibility4.h"
static Visibility4 visible4;
#endif
#ifdef RM10_TIMING444
#include "timing4.h"
#endif
static int busy,disabled,session_mode;
static atomic_int done;
static pthread_t thread;
static void *compress4(void *arg){
    Detail4 *job=arg;
    uint8_t *dst=job->data;
#ifdef ASYNC444
    if(job->pinned){
#ifdef RM10_OVERLAP444
        wait_visible4(&visible4,job->slot);
#endif
#ifdef CHROMA_NPU
        uint64_t t=us14();
        if(job->use_npu){
            CHECK4(submit14(job->fd));
            arrange14(job->data,NULL,NULL,0,FH4);
        }else stripe4(job->pinned,NULL,job->data,NULL,NULL,0,FH4);
        fprintf(stderr,"async14 %d %llu %u %u %u\n",job->use_npu,(unsigned long long)(us14()-t),
            job->use_npu?np14.meta.rga:0,job->use_npu?np14.meta.run:0,job->use_npu?np14.meta.export_us:0);
#else
#ifdef CHROMA_BENCH
        uint64_t t=au_clock();
#endif
        if(job->mapped){
            CHECK4(mpp_buffer_get_size(detail_enc->buffer)>=FN4);
            dst=mpp_buffer_get_ptr(detail_enc->buffer);
            CHECK4(dst && !mpp_buffer_sync_begin(detail_enc->buffer));
        }
        if(job->compact){
            // Build the index before this band leaves the cache.
            memset(job->patterns.pattern,0,sizeof(job->patterns.pattern));
            job->patterns.solid=0;
            for(int y=0;y<FH4;y+=16){
                int end=y+16>FH4?FH4:y+16;
                stripe4(job->pinned,NULL,dst,NULL,NULL,y,end);
                index15(&job->patterns,job->pinned,y,end);
            }
        }else stripe4(job->pinned,NULL,dst,NULL,NULL,0,FH4);
        if(job->mapped)CHECK4(!mpp_buffer_sync_end(detail_enc->buffer));
#ifdef CHROMA_BENCH
        fprintf(stderr,"async14 0 %llu 0 0 0\n",(unsigned long long)(au_clock()-t));
        if(job->compact)fprintf(stderr,"solid15 %u %u\n",job->patterns.solid,FH4*NX4);
#endif
#endif
    }
#endif
    job->bytes=ve_frame(detail_enc,dst,FN4,job->output,sizeof(job->output),1);
    atomic_store_explicit(&done,1,memory_order_release);
    return NULL;
}
static int launch4(void){
    atomic_store(&done,0);
    busy=!pthread_create(&thread,NULL,compress4,next);
    return busy;
}
static int finish4(void){
    if(!busy || !atomic_load_explicit(&done,memory_order_acquire))return 0;
    CHECK4(!pthread_join(thread,NULL));
    busy=0;
    if(next->bytes<=0){disabled=1;return 0;}
    if(next->bytes>DETAIL_LIMIT)return 0;
    Detail4 *old=cache;cache=next;next=old;
    return 1;
}
static int is_idr4(const uint8_t *p,int len){
    for(int i=0;i+4<len;i++)if(!p[i]&&!p[i+1]&&p[i+2]==1){
        int type=p[i+3]>>1&63;
        if(type<=31)return type==19 || type==20;
    }
    return 0;
}
#include "workers.h"
static AuLink link4={.fd=-1,.enabled=1};
static uint32_t gen;
static ino_t session4;
static unsigned frames,tagged,updates,repeats,oversize,requested;
static uint64_t bytes,side_bytes,packed_us,main_us,match_us;
static uint64_t last_job,last_idr;
// One MPP submission may overlap conversion into the other buffer.
// The previous correction belongs to that submission until the barrier.
typedef struct {
    uint64_t stamp,pack;
    unsigned index,good,generation;
    int native,export_test;
    Detail4 *ref;
    MppBuffer buffer;
    uint8_t mask[GRID_BYTES];
} Job4;
static Job4 job;
static pthread_t encoder4;
static pthread_barrier_t start4,end4;
static MppBuffer slots4[2];
static unsigned announced;
static uint64_t encode_begin4,encode_end4;
static int rgb_key4,rgb_size4;
#ifdef CHROMA_BENCH
#include "chroma/bench.h"
#endif
static void output4(int n,uint64_t p,uint64_t m){
    uint64_t stamp=job.stamp;
    int native=job.native,export_test=job.export_test;
    unsigned good=job.good;
    const uint8_t *mask=job.mask;
    int key=is_idr4(au,n);
    if(native)link4.flags=key;
    size_t extra=0;
    if(good){
        // Reannounce on IDRs or once per second. An unsent generation must
        // never be used for a tag without its independent detail picture.
        int full=announced!=job.generation || !last_idr || key || m-last_idr>=1000000;
        if(full){
            extra=budget4(au+n,sizeof(au)-n,n,job.generation,job.ref->output,job.ref->bytes,mask);
            if(extra){announced=job.generation;last_idr=m;repeats++;}
            else oversize++;
        }
        if(!extra && announced==job.generation)
            extra=budget4(au+n,sizeof(au)-n,n,job.generation,NULL,0,mask);
        if(extra)tagged++;
    }
    uint64_t e=au_clock();
    packed_us+=job.pack;main_us+=m-p;match_us+=e-m;
    if(native && au_send(&link4,au,n+extra,e)){au_close(&link4);return;}
    if(export_test){
        uint32_t hdr[2]={(uint32_t)(n+extra),(uint32_t)key};
        CHECK4(fwrite(hdr,sizeof(hdr),1,stdout)==1 && fwrite(au,n+extra,1,stdout)==1);
    }
    bytes+=n+extra;side_bytes+=extra;
#ifdef CHROMA_BENCH
    if(session_mode && job.index%20==0)alarm(7);
#else
    if(session_mode && job.index%60==0)alarm(7);
#endif
    if(job.index%(session_mode?600:30)==0)fprintf(stderr,"i=%u good=%u pack=%llu enc=%llu match=%llu age=%llu bytes=%d extra=%zu\n",
        job.index,good,(unsigned long long)(job.pack),(unsigned long long)(m-p),(unsigned long long)(e-m),
        (unsigned long long)(e-stamp),n,extra);
}

static void submit4(void){
    uint64_t stamp=job.stamp;
    int native=job.native;
    uint8_t *dst=mpp_buffer_get_ptr(job.buffer);
    int key=!job.index;
    if(native){
        struct stat st;
        if(!au_recent(&st) || st.st_ino!=session4){au_close(&link4);return;}
        au_begin(&link4,st.st_ino,&key,stamp,FW4,FH4);
        if(link4.fd<0)return;
    }
    uint64_t p=au_clock();
    main_enc->buffer=job.buffer;
    int n=ve_frame(main_enc,dst,FN4,au,2*FP4,key);
    CHECK4(n>=6 && n<=2*FP4);
    output4(n,p,au_clock());
}
static void *encode_loop4(void *opaque){
    (void)opaque;
    for(;;){
        pthread_barrier_wait(&start4);
        if(!job.buffer)return NULL;
        if(direct4){
            encode_begin4=au_clock();
            rgb_size4=rgb_encode4(job.buffer,rgb_key4);
            encode_end4=au_clock();
        }else submit4();
        pthread_barrier_wait(&end4);
    }
}
static void pipe_init4(void){
    if(!direct4){
        slots4[0]=main_enc->buffer;
        CHECK4(!mpp_buffer_get(main_enc->group,&slots4[1],mpp_buffer_get_size(slots4[0])));
    }
    CHECK4(!pthread_barrier_init(&start4,NULL,2));
    CHECK4(!pthread_barrier_init(&end4,NULL,2));
    CHECK4(!pthread_create(&encoder4,NULL,encode_loop4,NULL));
}
static void pipe_stop4(void){
    if(frames && !direct4)pthread_barrier_wait(&end4);
    job.buffer=NULL;
    pthread_barrier_wait(&start4);
    CHECK4(!pthread_join(encoder4,NULL));
    if(!direct4){main_enc->buffer=slots4[0];mpp_buffer_put(slots4[1]);}
    pthread_barrier_destroy(&start4);
    pthread_barrier_destroy(&end4);
}
static void process4(const uint8_t *rgb,uint64_t stamp,int native,int export_test){
    MppBuffer target=slots4[frames&1];
    uint64_t t=au_clock();
    uint8_t *dst=mpp_buffer_get_ptr(target);
    CHECK4(dst && !mpp_buffer_sync_begin(target));
    if(finish4()){
        gen=(gen+1)&0x3fffffffu;
        if(!gen)gen=1;
        updates++;
    }
    int snapshot=!disabled && !busy && frames>=8 && t-last_job>=500000;
    uint8_t mask[GRID_BYTES]={0};
    unsigned good=convert4(rgb,dst,snapshot?next->data:NULL,cache->bytes?cache->data:NULL,mask);
    CHECK4(!mpp_buffer_sync_end(target));
    uint64_t m=au_clock();
    if(frames)pthread_barrier_wait(&end4);
    job=(Job4){.stamp=stamp,.index=frames,.native=native,.export_test=export_test,
               .buffer=target,.pack=m-t,.good=good,.ref=cache,.generation=gen};
    memcpy(job.mask,mask,sizeof(mask));
    pthread_barrier_wait(&start4);
    // Never wait for detail in the capture loop. The encoder handles one
    // independently decodable snapshot at a time, at most twice a second.
    if(snapshot && good<NT4){
        last_job=m;
        if(!launch4())disabled=1;
        else requested++;
    }
    frames++;
}
// Submit the completed CIF slot immediately. The CPU may read RGB concurrently
// for detail, but the slot remains held by the consumer until both readers end.
static void process_rgb4(const uint8_t *rgb,uint64_t stamp,MppBuffer input){
    struct stat st;
    int key=!frames;
    if(!au_recent(&st) || st.st_ino!=session4)return;
    au_begin(&link4,st.st_ino,&key,stamp,FW4,FH4);
    if(link4.fd<0)return;
#ifdef CHROMA_BENCH
    begin14(stamp);
#endif
    if(finish4()){
        gen=(gen+1)&0x3fffffffu;
        if(!gen)gen=1;
        updates++;
    }
    job=(Job4){.stamp=stamp,.index=frames,.native=1,.buffer=input,.ref=cache,.generation=gen};
    rgb_key4=key;
#ifdef RM10_ASYNC444
#ifdef CHROMA_BENCH
    inline15=mode14==INLINE15;
#else
    inline15=session_mode;
#endif
    if(!inline15)
#endif
    pthread_barrier_wait(&start4);
    uint64_t t=au_clock();
    // A tile mismatch is always checked for the current picture. Only
    // materialize a new full-size residual when the previous mask actually
    // requested it. Cursor-sized changes need not occupy the encoder twice
    // per second. Unmatched tiles continue to use their current base UV.
    static unsigned invalid;
#ifdef CHROMA_NPU
    const int background=mode14==ASYNC_CPU14 || mode14==ASYNC_NPU14;
#elif defined(RM10_ASYNC444)
    const int background=session_mode;
#endif
    uint64_t age=t-last_job;
    int snapshot=!disabled && !busy && frames>=8 && age>=500000 &&
        (!cache->bytes || invalid>NT4/50 || (invalid && age>=2000000));
#ifdef CHROMA_BENCH
    if(mode14==BASE14 || mode14==SHADOW14){
        snapshot=mode14==SHADOW14 && !busy && age>=500000;
        invalid=0;
        // Keep good=0 and the mask empty even after a shadow completion.
    }else
#endif
#ifdef ASYNC444
    if(background){
#ifdef RM10_ASYNC444
        if(inline15){
            // The consumer is the sole MPP owner. Never wake a fifth
            // foreground thread just to send the completed frame.
            if(cache->bytes){
                CHECK4(cache->pinned);
                compare_rgb14=1;
                pool4.rgb=rgb;pool4.ref=cache->pinned;
                memset(pool4.dirty,0,sizeof(pool4.dirty));
                pthread_barrier_wait(&pool4.start);
            }
            encode_begin4=au_clock();
            rgb_size4=rgb_encode4(input,key);
            encode_end4=au_clock();
            if(cache->bytes){
                pthread_barrier_wait(&pool4.finish);
                compare_rgb14=0;
                for(int i=0;i<NT4;i++)if(!pool4.dirty[i]){
                    grid_set(job.mask,i,1);
                    job.good++;
                }
                for(int n=1;n<WORKERS4;n++)
                    if(finished15[n]-t>job.pack)job.pack=finished15[n]-t;
            }
            invalid=NT4-job.good;
        }else
#endif
        if(cache->bytes){
            CHECK4(cache->pinned);
            compare_rgb14=1;
            job.good=convert4(rgb,NULL,NULL,cache->pinned,job.mask);
            compare_rgb14=0;
            invalid=NT4-job.good;
            job.pack=au_clock()-t;
        }else invalid=NT4;
    }else
#endif
    if(snapshot || cache->bytes){
#ifdef CHROMA_NPU
        if(mode14==NPU14){
            CHECK4(submit14(mpp_buffer_get_fd(input)));
            rgb=(const uint8_t*)np14.ptr;
        }
#endif
        job.good=convert4(rgb,NULL,snapshot?next->data:NULL,cache->bytes?cache->data:NULL,job.mask);
        invalid=NT4-job.good;
        job.pack=au_clock()-t;
    }
#ifdef CHROMA_BENCH
    uint64_t pack_end=au_clock();
#ifdef RM10_ASYNC444
    if(inline15)pack_end=t+job.pack;
#endif
    unsigned prior=requested;
#endif
#ifdef RM10_ASYNC444
    if(!inline15)
#endif
    pthread_barrier_wait(&end4);
    output4(rgb_size4,encode_begin4,encode_end4);
#ifdef RM10_TIMING444
    if(frames>=60){
        sample_time4(&submit_time4,encode_begin4-stamp);
        sample_time4(&encode_time4,encode_end4-encode_begin4);
        sample_time4(&tail_time4,au_clock()-encode_end4);
    }
#endif
    job.buffer=NULL;
    if(snapshot && job.good<NT4){
#ifdef ASYNC444
        next->pinned=background?rgb:NULL;
        next->slot=current14;
#ifdef CHROMA_NPU
        next->use_npu=mode14==ASYNC_NPU14;
        next->fd=mpp_buffer_get_fd(input);
#elif defined(CHROMA_BENCH)
        next->compact=mode14==SOLID15;
        next->mapped=mode14>=MAPPED15;
#else
        next->compact=0;
        next->mapped=1;
#endif
#endif
        last_job=au_clock();
        if(!launch4())disabled=1;
        else requested++;
    }
#ifdef CHROMA_BENCH
    end14(pack_end,requested!=prior);
#endif
    frames++;
}
#include "capture.h"
int main(int argc,char **argv){
    const struct rlimit no_core={0,0};
    CHECK4(argc==2 && getuid()!=0 && !setrlimit(RLIMIT_CORE,&no_core));
    int fixture=!strcmp(argv[1],"dma-bars") || !strcmp(argv[1],"dma-bars-bgr");
    session_mode=!strcmp(argv[1],"session444");
    direct4=session_mode || fixture || !strcmp(argv[1],"dma") || !strcmp(argv[1],"dma444");
    if(!strcmp(argv[1],"dma-bars-bgr") || (direct4 && !fixture && getenv("RM10_BGR") &&
       !strcmp(getenv("RM10_BGR"),"1")))rgb_fmt4=MPP_FMT_BGR888;
    int desktop=!strcmp(argv[1],"desktop");
    int replay=!strcmp(argv[1],"replay"), chart=!strcmp(argv[1],"chart"),
        moon=(direct4 && !fixture) || desktop || !strcmp(argv[1],"moonlight"),
        plain=!strcmp(argv[1],"baseline") || !strcmp(argv[1],"dma") || fixture;
    CHECK4(replay || chart || moon || plain);
    alarm(45);
    CHECK4(getrandom(&gen,sizeof(gen),0)==sizeof(gen));
    if(replay || !strcmp(argv[1],"baseline")){
        CHECK4(!isatty(1) && fread(raw,1,sizeof(raw),stdin)==sizeof(raw));
    }
    if(moon){
        struct stat st;
        CHECK4(!lease4(&st,NULL));
        session4=st.st_ino;
    }
    int primary=30000,secondary=20000;
    if(session_mode){
        // Honor both the session lease and the configured ceiling. The
        // auxiliary context emits at most two independent IDRs per second.
        const char *kbps=getenv("RM10_RGB_KBPS");
        char *end;
        CHECK4(kbps);
        long rate=strtol(kbps,&end,10);
        CHECK4(!*end && rate>=1000 && rate<=60000);
        int reserve=rate/10;
        if(reserve>2000) reserve=2000;
        secondary=reserve;
        primary=rate-reserve;
        alarm(9);
        fprintf(stderr,"rgb444 target=%ld main=%d detail=%d\n",rate,primary,secondary);
    }
    main_enc=ve_create(FW4,FH4,265,primary,60);
    if(!plain){
        detail_enc=ve_create(FW4,FH4,265,secondary,1);
        if(detail_enc){
            int d_target=secondary*1000;
            if(d_target>1400000) d_target=1400000;
            mpp_enc_cfg_set_s32(detail_enc->cfg,"rc:fps_in_num",2);
            mpp_enc_cfg_set_s32(detail_enc->cfg,"rc:fps_out_num",2);
            mpp_enc_cfg_set_s32(detail_enc->cfg,"rc:bps_target",d_target);
            mpp_enc_cfg_set_s32(detail_enc->cfg,"rc:bps_max",d_target/16*17);
            mpp_enc_cfg_set_s32(detail_enc->cfg,"rc:bps_min",d_target/16);
            CHECK4(!detail_enc->api->control(detail_enc->ctx,MPP_ENC_SET_CFG,detail_enc->cfg));
        }
    }
    disabled=!detail_enc;
    CHECK4(main_enc && (plain || detail_enc));
#ifdef CHROMA_BENCH
    CHECK4(session_mode && FW4==2304 && FH4==1440);
#endif
    if(fixture){rgb_fixture4();ve_free(main_enc);return 0;}
    if(!direct4 || !plain)init4();
    pipe_init4();
    int success=1;
    uint64_t start=au_clock();
    if(replay || (plain && !direct4)){
        for(unsigned i=0;i<180;i++){
            uint64_t due=start+i*1000000ull/60,now=au_clock();
            if(now<due) usleep(due-now);
            // Introduce an exactly bounded moving patch, then restore its bytes.
            int off=3*(416*FW4+960);
            if(i>=60 && i<120)for(int j=0;j<192;j++)raw[off+j]^=(uint8_t)(i*(j%3+1)+j);
            process4(raw,au_clock(),0,1);
            if(i>=60 && i<120)for(int j=0;j<192;j++)raw[off+j]^=(uint8_t)(i*(j%3+1)+j);
        }
    }else success=camera4(moon,desktop);
    pipe_stop4();
#ifdef CHROMA_BENCH
    dump14();
#ifdef CHROMA_NPU
    close14();
#endif
#endif
    double elapsed=(au_clock()-start)/1e6;
    if(!direct4 || !plain)stop4();
    if(busy)CHECK4(!pthread_join(thread,NULL));
    au_close(&link4);
    if(detail_enc)ve_free(detail_enc);
    ve_free(main_enc);
    CHECK4(frames);
    fprintf(stderr,"frames=%u seconds=%.4f fps=%.3f tagged=%u requested=%u updates=%u sent=%u oversize=%u bytes=%llu extra=%llu pack_us=%llu enc_us=%llu match_us=%llu\n",
        frames,elapsed,frames/elapsed,tagged,requested,updates,repeats,oversize,
        (unsigned long long)bytes,(unsigned long long)side_bytes,
        (unsigned long long)(packed_us/frames),(unsigned long long)(main_us/frames),(unsigned long long)(match_us/frames));
    return success && (session_mode || plain || (updates && tagged))?0:3;
}
