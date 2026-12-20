// SPDX-License-Identifier: GPL-2.0
// Optional worker in a separate process. The DVBM kernel checks process ownership
// of each HEVC submission. No extra DMA import or pixel read on the primary.
#pragma once
#define RM10_MAIN_GEOMETRY
#include "residual.h"
#include "selfpath.h"
#include "extension.h"
#ifdef VE_BLOCK422
#include "blocks.h"
_Static_assert(GRID_COUNT<=2430 && AH*3==H,"block profile");
#endif
#ifdef VE_CPU422
#if !defined(VE_BLOCK422) || !defined(VE_REUSE422) || !defined(VE_ISP_SCHEDULE)
#error CPU422 requires the scheduled adaptive block profile with reuse
#endif
#include "cpu422.h"
#endif
#include <sched.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <stddef.h>
#ifdef VE_NPU_ROI
#include "../npu-roi/client.h"
#endif

struct tuning {
    unsigned enabled,cap,qp,detail,settle,repeat,wait;
};
static struct tuning get_tuning(void) {
    struct tuning t={0,0,9,20,150,5000,0},q;
    FILE *f=fopen("/run/rm10-moonlight/video","r");
    if(!f) return t;
    int n=fscanf(f,"%u %u %u %u %u %u %u",&q.enabled,&q.cap,&q.qp,&q.detail,
                  &q.settle,&q.repeat,&q.wait);
    fclose(f);
    if(n==7 && q.enabled<=1 && (!q.cap || (q.cap>=5 && q.cap<=60)) &&
       q.qp<=12 && q.detail>=5 && q.detail<=30 && q.settle>=150 && q.settle<=2000 &&
       q.repeat>=500 && q.repeat<=10000 && q.wait<=3500) t=q;
    return t;
}

struct decision {
    int64_t sof;
#ifdef VE_NPU_ROI
    struct text_map text;
#endif
#ifdef VE_BLOCK422
    uint8_t mask[GRID_BYTES];
    uint8_t partial;
#endif
    uint32_t generation;
    uint32_t bytes;
    uint8_t data[DETAIL_LIMIT];
};
#define DECISION offsetof(struct decision,data)

// UV must match in full. Luma-only edits require no chroma refresh.
// Nothing derived from the desktop is persisted or logged by this worker.
#ifndef VE_BLOCK422
static int same_scene(const uint8_t *a, const uint8_t *b) {
    return memcmp(a+P,b,P)==0;
}
#endif
static void side_demote(void) {
    struct sched_param sp = {0};
    (void)sched_setscheduler(0, SCHED_OTHER, &sp);
    (void)setpriority(PRIO_PROCESS, 0, 10);
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if (cpus >= 4) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(0, &set);
        (void)sched_setaffinity(0, sizeof(set), &set);
    }
}

static void side_worker(int sock,struct tuning t) {
    side_demote();
    char go;
    if(recv(sock,&go,1,0)!=1 || go!='G') return;
#ifdef VE_ISP_SCHEDULE
    const char *reuse=getenv("RM10_REUSE");
    int cache_active=!(reuse && !strcmp(reuse,"0"));
    (void)cache_active;
    const int job_trace=getenv("RM10_SESSION_TRACE")!=NULL;
#endif
    struct side_cam cam;
    if(side_open(&cam)) return;
#ifdef VE_NPU_ROI
    struct text_client client;
    client=(struct text_client){.fd=-1};
    int64_t first_sof=0;
    int started=0;
#endif
    struct decision *note=NULL;
    uint8_t *prior=malloc(P);
    note=calloc(1,sizeof(*note));
#ifdef VE_CPU422
    struct cpu422 *cpu=cpu_start(t.detail);
    if(!cpu || !prior || !note) goto done;
#else
    uint8_t *out=NULL;
    Encoder *enc=ve_create_parts(W,AH,265,(int)t.detail*1000,1,0);
    if(enc) {
        MppBufferGroup cg=NULL;
        MppBuffer cb=NULL;
        size_t alloc=(size_t)((W+63)&~63)*((AH+63)&~63)*3/2;
        if(!mpp_buffer_group_get_internal(&cg,MPP_BUFFER_TYPE_DRM|MPP_BUFFER_FLAGS_CACHABLE) &&
           !mpp_buffer_get(cg,&cb,alloc)) {
            mpp_buffer_put(enc->buffer);
            mpp_buffer_group_put(enc->group);
            enc->buffer=cb;
            enc->group=cg;
        } else {
            if(cb) mpp_buffer_put(cb);
            if(cg) mpp_buffer_group_put(cg);
        }
        int rate_2fps=(int)((int64_t)t.detail*1000*2/60);
        if(rate_2fps<200000) rate_2fps=200000;
        if(rate_2fps>1400000) rate_2fps=1400000;
        mpp_enc_cfg_set_s32(enc->cfg,"rc:fps_in_num",2);
        mpp_enc_cfg_set_s32(enc->cfg,"rc:fps_out_num",2);
        mpp_enc_cfg_set_s32(enc->cfg,"rc:bps_target",rate_2fps);
        mpp_enc_cfg_set_s32(enc->cfg,"rc:bps_max",rate_2fps/16*17);
        mpp_enc_cfg_set_s32(enc->cfg,"rc:bps_min",rate_2fps/16);
        if(enc->api->control(enc->ctx,MPP_ENC_SET_CFG,enc->cfg)) goto done;
    }
    uint8_t *mapped=enc?mpp_buffer_get_ptr(enc->buffer):NULL;
    out=malloc(P);
    if(!enc || !mapped || !note || !prior || !out) goto done;
#endif
    uint32_t generation=0,valid=0;
#ifdef VE_BLOCK422
    struct grid g={0};
#else
    int64_t since=0,attempt=0;
#endif
#ifdef VE_REUSE422
    int cached_bytes=0;
    unsigned reused=0,encoded=0;
#endif
    int produced=0;
    for(;;) {
        struct pollfd p[2]={{cam.fd,POLLIN,0},{sock,POLLIN,0}};
        if(poll(p,2,800)<=0 || p[1].revents || !(p[0].revents&POLLIN)) break;
        struct v4l2_buffer b;
        int status=side_next(&cam,&b);
        if(status<0) break;
        if(!status) continue;
        int64_t sof=(int64_t)b.timestamp.tv_sec*1000000000+(int64_t)b.timestamp.tv_usec*1000;
        const uint8_t *pic=cam.ptr[b.index];
#ifdef VE_NPU_ROI
        if(!first_sof) first_sof=sof;
        if(!started && sof-first_sof>=1000000000LL) {
            started=1;
            text_start(&client);
        }
#ifdef VE_ROI_RGA
        text_tick_dma(&client,sof,cam.fd,b.index);
#else
        text_tick(&client,sof,pic);
#endif
        note->text=client.map;
#endif
#ifdef VE_BLOCK422
#ifdef VE_CPU422
        if(g.last && (sof<=g.last || sof-g.last>100000000LL)) cpu->obsolete=1;
#endif
        grid_observe(&g,prior,pic+P,sof,(int64_t)t.settle*1000000);
        if(side_queue(&cam,b.index)) break;
        note->sof=sof;
#ifdef VE_CPU422
        if(atomic_load(&cpu->state)==CPU_FAILED) break;
        if(atomic_load(&cpu->state)==CPU_READY) {
            if(job_trace) fprintf(stderr,"NV16 CPU %" PRId64 " %" PRId64 " %" PRId64 " %d\n",
                                  cpu->sof,cpu->submitted,cpu->finished,cpu->bytes);
            int n=cpu_accept(cpu,&g,note->data);
            if(n) {
                if(++generation>=0x40000000u) break;
                valid=generation;
                cached_bytes=produced=n;
            }
        }
#endif
        note->generation=g.usable?valid:0;
        note->partial=g.usable<GRID_COUNT;
        memcpy(note->mask,g.valid,GRID_BYTES);
#ifdef VE_REUSE422
        if(!g.usable) cached_bytes=0;
#endif
        if(!g.usable) produced=0;
        note->bytes=produced;
#else
        int same=since && same_scene(pic,prior);
        if(!same) {
            since=sof;
#ifdef VE_REUSE422
            cached_bytes=0;
#endif
            valid=0;
            produced=0;
            memcpy(prior,pic+P,P);
        }
        if(side_queue(&cam,b.index)) break;
        int settled=same && sof-since>=(int64_t)t.settle*1000000;
        note->sof=sof;
        note->generation=settled ? valid : 0;
        note->bytes=settled ? produced : 0;
#endif
        ssize_t sent=send(sock,note,DECISION+note->bytes,MSG_DONTWAIT|MSG_NOSIGNAL);
        if(sent<0 && errno!=EAGAIN) break;
        if(sent>0) produced=0;
#ifdef VE_BLOCK422
        if(produced || !grid_due(&g,(int64_t)t.repeat*1000000)) continue;
#ifdef VE_CPU422
        if(atomic_load(&cpu->state)!=CPU_IDLE) continue;
#endif
        g.attempt=sof;
#ifdef VE_REUSE422
        if(g.usable>0 && g.usable==g.stable && valid && cached_bytes
#ifdef VE_ISP_SCHEDULE
           && cache_active
#endif
        ) {
            produced=cached_bytes;
            reused++;
#ifdef VE_ISP_SCHEDULE
            if(job_trace) fprintf(stderr,"NV16 job %" PRId64 " 0 0 0 1\n",sof);
#endif
            continue;
        }
        encoded++;
#endif
#else
        if(!settled || produced || (valid && sof-attempt<(int64_t)t.repeat*1000000) ||
           sof-attempt<500000000) continue;
        attempt=sof;
#ifdef VE_REUSE422
        // Only the full-plane worker proves equality of all NV16 UV
        // bytes. Re-publish its last valid independent picture on schedule.
        // note->data survives send(). A UV change cancels an unsent repeat.
        if(valid && cached_bytes
#ifdef VE_ISP_SCHEDULE
           && cache_active
#endif
        ) {
            produced=cached_bytes;
            reused++;
#ifdef VE_ISP_SCHEDULE
            if(job_trace) fprintf(stderr,"NV16 job %" PRId64 " 0 0 0 1\n",sof);
#endif
            continue;
        }
        encoded++;
#endif
#endif
#ifdef VE_CPU422
        if(!cpu_submit(cpu,&g,prior)) break;
#else
#ifdef VE_ISP_SCHEDULE
        int64_t packing=ns();
#endif
        if(mpp_buffer_sync_begin(enc->buffer)) break;
        split_uv(prior,NULL,mapped);
#ifdef VE_BLOCK422
        if(g.stable<GRID_COUNT) grid_neutral(mapped,g.steady);
#endif
        if(mpp_buffer_sync_end(enc->buffer)) break;
#ifdef VE_ISP_SCHEDULE
        int64_t submit=ns();
#endif
        int n=ve_frame(enc,mapped,P/2,out,P,1);
#ifdef VE_ISP_SCHEDULE
        if(job_trace) fprintf(stderr,"NV16 job %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 " 0\n",sof,packing,submit,ns());
#endif
        if(n<6) break;
        if(n>DETAIL_LIMIT) continue;
        memcpy(note->data,out,(size_t)n);
        produced=n;
        valid=++generation;
#ifdef VE_BLOCK422
        if(valid>=0x40000000u) break;
        memcpy(g.valid,g.steady,GRID_BYTES);
#ifdef VE_REUSE422
        cached_bytes=n;
#endif
#elif defined(VE_REUSE422)
        cached_bytes=n;
#endif
#endif
    }
#if defined(VE_REUSE422)
    if(getenv("RM10_SESSION_TRACE"))
        fprintf(stderr,"NV16 side encodes=%u reuse=%u\n",encoded,reused);
#endif
done:
#ifdef VE_NPU_ROI
    text_stop(&client);
#endif
    side_close(&cam);
#ifdef VE_CPU422
    if(cpu) fprintf(stderr,"NV16 CPU accepted=%u stale=%u oversize=%u failed=%d\n",
                    cpu->accepted,cpu->stale,cpu->oversize,atomic_load(&cpu->state)==CPU_FAILED);
    else fprintf(stderr,"NV16 CPU worker unavailable\n");
    cpu_stop(cpu);
#else
    ve_free(enc);
    free(out);
#endif
    free(note); free(prior);
}

struct enhancement {
#ifdef VE_NPU_ROI
    struct text_map text;
    MppEncROIRegion regions[MAX_BOX];
    uint64_t updates,used,frames,boxes,infer_us;
#endif
    pid_t pid;
    int sock,waiting,buffered;
    unsigned deadline_us,cache_id,published;
    int64_t prev_sof;
    uint64_t applied,full,late,moving;
    struct decision note;
    uint8_t encoded[SEI_LIMIT];
    size_t len;
#ifdef VE_BLOCK422
    uint8_t payload[DETAIL_LIMIT];
    size_t payload_size;
    uint64_t partial;
#endif
};

static struct enhancement *side_start(struct tuning t) {
    if(!t.enabled) return NULL;
    struct enhancement *s=calloc(1,sizeof(*s));
    int pair[2];
    if(!s || socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair)) {
        free(s);
        return NULL;
    }
    pid_t parent=getpid();
    s->pid=fork();
    if(!s->pid) {
        if(prctl(PR_SET_PDEATHSIG,SIGKILL) || getppid()!=parent ||
           dup2(pair[1],3)<0 || syscall(SYS_close_range,4u,~0u,0u)) _exit(1);
        // MPP initializes DMA heap descriptors before main(). Re-exec to
        // reacquire them and isolate the auxiliary context from DVBM.
        side_demote();
        if(fcntl(3,F_SETFD,0)<0 || dup2(STDIN_FILENO,STDOUT_FILENO)<0) _exit(1);
        execl("/proc/self/exe","picture","adaptive-side",(char *)NULL);
        _exit(1);
    }
    close(pair[1]);
    if(s->pid<0) { close(pair[0]);free(s);return NULL; }
    s->sock=pair[0]; s->deadline_us=t.wait;
    return s;
}
static void side_finish(struct enhancement *s) {
    if(!s) return;
#ifdef VE_NPU_ROI
    fprintf(stderr,"ROI frames=%" PRIu64 " used=%" PRIu64 " boxes=%" PRIu64
            " updates=%" PRIu64 " infer_us=%" PRIu64 "\n",
            s->frames,s->used,s->boxes,s->updates,s->infer_us);
#endif
#ifdef VE_BLOCK422
    fprintf(stderr,"GRID partial=%" PRIu64 "\n",s->partial);
#endif
    if(s->sock>=0) close(s->sock);
    for(int i=0;i<50;i++) {
        pid_t n=waitpid(s->pid,NULL,WNOHANG);
        if(n==s->pid || (n<0 && errno==ECHILD)) { s->pid=0;break; }
        usleep(10000);
    }
    if(s->pid>0) { kill(s->pid,SIGKILL); waitpid(s->pid,NULL,0); }
    fprintf(stderr,"NV16 applied=%llu updates=%llu late=%llu moving=%llu\n",
            (unsigned long long)s->applied,(unsigned long long)s->full,
            (unsigned long long)s->late,(unsigned long long)s->moving);
    free(s);
}

// Match the same ISP SOF, or the previous one with a decoder equality guard.
// On this board selfpath timestamps differ by 1–4 us from the main path.
// No wait while moving. A missed deadline leaves an ordinary HEVC picture.
static int augment(struct enhancement *s,int64_t sof,int64_t end,uint8_t *out,int n,int key,int paused) {
    if(!s || s->sock<0) return n;
    // Keep draining matching sidepath decisions during congestion, so
    // resuming never serves stale UV or a reference-only SEI to the client.
    if(paused) s->published=0;
    int64_t limit=paused ? end : end+1000LL*s->deadline_us;
    int64_t prev=s->prev_sof;
    s->prev_sof=sof;
    for(int tries=0;tries<8;tries++) {
        struct decision *d=&s->note;
        int fresh=0;
        if(s->buffered) {
            s->buffered=0;
        } else {
            ssize_t got=recv(s->sock,d,sizeof(*d),MSG_DONTWAIT|MSG_TRUNC);
            if(got<0 && (errno==EAGAIN || errno==EINTR)) {
                int64_t left=limit-ns();
                if(!s->waiting || left<=0) break;
                struct pollfd p={.fd=s->sock,.events=POLLIN};
                struct timespec tv={.tv_nsec=left};
                if(ppoll(&p,1,&tv,NULL)<=0) break;
                continue;
            }
            if(got<(ssize_t)DECISION || d->bytes>DETAIL_LIMIT ||
                (size_t)got!=DECISION+d->bytes) {
#ifdef VE_NPU_ROI
                s->text=(struct text_map){0};
#endif
                close(s->sock);s->sock=-1;break;
            }
            fresh=1;
        }
        if(fresh) {
#ifdef VE_NPU_ROI
            if(d->text.sof>s->text.sof && text_valid(&d->text,ns())) {
                s->text=d->text;
                s->updates+=!!d->text.infer_us;
                s->infer_us+=d->text.infer_us;
            }
#endif
            s->waiting=d->generation!=0;
            if(d->bytes && d->generation) {
#if defined(VE_REUSE422) && !defined(VE_BLOCK422)
                // A periodic repeat repairs a missing residual, even for a
                // client that has not received an intervening main HEVC IDR.
                if(d->generation==s->cache_id) s->published=0;
#endif
                s->len=detail_sei(s->encoded,sizeof(s->encoded),d->generation | (!s->deadline_us ? 0x80000000u : 0),d->data,d->bytes);
#ifdef VE_BLOCK422
                memcpy(s->payload,d->data,d->bytes);
                s->payload_size=d->bytes;
#endif
                s->cache_id=d->generation;
            }
        }
        if(paused) continue;
        // Zero-wait mode can use the previous capture only if the receiver
        // also verifies the two decoded base frames are byte-identical.
        int delayed=!s->deadline_us && sof>prev && sof-prev<(W==3440?28000000:19000000) && prev &&
                    llabs(d->sof-prev)<250000;
        if(!delayed && d->sof<sof-250000) continue;
        if(d->sof>sof+250000) { s->buffered=1; break; }
        if(!d->generation) { s->moving++;return n; }
        if(!s->len || s->cache_id!=d->generation) break;
#ifdef VE_BLOCK422
        if(d->partial) {
            int send_all=key || s->published!=d->generation;
            size_t bytes=grid_sei(out+n,FULL-n,d->generation |
                (!s->deadline_us?0x80000000u:0),s->payload,
                send_all?s->payload_size:0,d->mask);
            if(!bytes) break;
            if(send_all) { s->full++; s->published=d->generation; }
            s->partial++;
            s->applied++;
            return n+(int)bytes;
        }
#endif
        if(key || s->published!=d->generation) {
            if((size_t)n+s->len>FULL) break;
            memcpy(out+n,s->encoded,s->len);
            n+=(int)s->len;
            s->full++;
            s->published=d->generation;
        } else {
            size_t bytes=detail_sei(out+n,FULL-n,d->generation | (!s->deadline_us ? 0x80000000u : 0),NULL,0);
            if(!bytes) break;
            n+=(int)bytes;
        }
        s->applied++;
        return n;
    }
    s->late++;
    return n;
}
