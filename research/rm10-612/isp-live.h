// SPDX-License-Identifier: GPL-2.0
// One ISP write, one imported DMA-BUF, one VEPU511 HEVC job per picture.
#pragma once
#include <sched.h>
#include "isp-phase.h"
#include "isp-refusal.h"
#include "live-rate.h"
#ifdef VE_ADAPTIVE
#include "dual422/adaptive.h"
#endif
struct live_parts {
    struct prefix_state prefix;
    unsigned previous;
};

static void live_prefix(void *opaque,const void *data,size_t n) {
    if(wire<0) return;
    struct rm10_live x;
    CHECK(!ioctl(gate,RM10_LIVE,&x) && x.sof && x.launch && x.cfg==0x33);
    // Only release a prefix from the selected frame, with the consumer
    // still behind the producer. Both lines come from a single MMIO read.
    unsigned src=x.mid_src & 0x3fff, read=(x.mid_src>>16) & 0x3fff;
    CHECK(x.slice && (x.mid_isp & (1u<<27)) && ((x.mid_isp>>16)&255)==x.frame);
    CHECK(read && read<=src && src<=H);
    // A post-gap job can report dvbm_fcnt_late only at completion.
    // Keep its complete bitstream local until RM10_END validates it.
    struct live_parts *parts=opaque;
    if(!isp_prefix_allowed(parts->previous,x.seq)) return;
    parts->prefix.sof=(int64_t)x.sof;
    prefix_send(&parts->prefix,data,n);
}

static unsigned live_mode(unsigned requested,uint64_t previous_sof) {
#ifdef VE_ISP_SCHEDULE
    // A cold worker has no previous accepted frame. Qualify the first
    // counter transition with the narrow reset gate, including controls.
    if(requested==69 && !previous_sof && getenv("RM10_SESSION_KBPS")) return 70;
#endif
    if(requested!=69 || !previous_sof) return requested;
    uint64_t age=((uint64_t)ns()-previous_sof)/1000;
    if(!isp_must_disconnect(age)) return requested;
    // A phase estimate cannot guarantee when the HAL reaches the gate.
    // Aim away from blanking but require an actual FIFO reset for this job.
    int delay=isp_rearm_delay(age);
    if(delay>0) usleep((unsigned)delay);
    return 70;
}

static _Atomic int isp_watch;
static volatile sig_atomic_t live_stop;
static void live_signal(int sig) {
    (void)sig;
    live_stop=1;
}
static void *report_live(void *unused) {
    (void)unused;
    while (isp_watch) {
        struct rm10_ids d;
        struct rm10_live x;
        if(!ioctl(gate,RM10_IDS,&d) && (d.isp || d.ctrl) &&
           !ioctl(gate,RM10_LIVE,&x) && !x.sof) {
            fprintf(stderr,"unarmed %u isp=%08x buf=%08x ctrl=%08x cfg=%08x id=%08x want=%08x wm=%08x\n",
                    d.armed,d.isp,d.slot,d.ctrl,d.cfg,d.actual,d.wanted,d.wm);
            return NULL;
        }
        usleep(8000);
    }
    return NULL;
}
static void live_set_rt(void) {
    struct sched_param sp = { .sched_priority = 45 };
    if (sched_setscheduler(0, SCHED_FIFO, &sp))
        fprintf(stderr, "DVBM RT priority unavailable (%d)\n", errno);
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if (cpus >= 4) {
        cpu_set_t set;
        CPU_ZERO(&set);
        CPU_SET(1, &set);
        if (sched_setaffinity(0, sizeof(set), &set))
            fprintf(stderr, "DVBM CPU affinity unavailable (%d)\n", errno);
    }
}

static void live_cleanup(struct live_rate *live,Encoder *enc,
#ifdef VE_ADAPTIVE
                         struct enhancement *extra,
#endif
                         int dma,int fd,uint8_t *out,int wire_fd) {
    if(live && live->fd>=0) { close(live->fd); unlink(live->path); live->fd=-1; }
    if(enc) ve_free(enc);
#ifdef VE_ADAPTIVE
    if(extra) side_finish(extra);
#endif
    if(dma>=0) close(dma);
    if(fd>=0) stop_wrap(fd);
    free(out);
    if(wire_fd>=0) close(wire_fd);
}
// Keep the larger limit private to live capture. Other probes also use
// number() for file descriptors, register selectors and buffer indices.
static int isp_live(const char *length,const char *dest,int refresh) {
    char *endptr;
    long frames=strtol(length,&endptr,10);
    const char *rate=getenv("RM10_SESSION_KBPS");
    int session=rate!=NULL, kbps=LAB_RATE;
    CHECK(length[0] && !*endptr && (session ? !strcmp(length,"0") :
                                  frames>=60 && frames<=432180));
    if(session) {
        long target=strtol(rate,&endptr,10);
        CHECK(*rate && !*endptr && target>=1000 && target<=60000);
        CHECK(!strcmp(dest,"direct") && !refresh);
        kbps=(int)target;
    }
    trace_video=!session || getenv("RM10_SESSION_TRACE")!=NULL;
    const char *node=getenv("RM10_ISP_MAINPATH");
    const char *fdstr=getenv("RM10_GATE_FD");
    const char *setting_id=getenv("RM10_LIVE_MODE");
    int local=!strcmp(dest,"verify");
    CHECK(node && fdstr && setting_id);
    CHECK((local || !strcmp(dest,"direct")) && signal(SIGPIPE,SIG_IGN)!=SIG_ERR);
    live_stop=0;
    struct sigaction sa={.sa_handler=live_signal};
    sigemptyset(&sa.sa_mask);
    CHECK(!sigaction(SIGTERM,&sa,NULL) && !sigaction(SIGINT,&sa,NULL));
    gate=number(fdstr);
    unsigned variant=number(setting_id);
    CHECK(gate>2 && (variant==69 || variant==70) && !ioctl(gate,RM10_VARIANT,&variant));
    CHECK(!setting("RM10_WAIT_FD") && !setting("RM10_DUMMY_FD") && !setting("RM10_LOW_FD"));
#ifdef VE_ADAPTIVE
    struct tuning tune=get_tuning();
    if(session) {
        if(tune.cap && kbps>(int)tune.cap*1000) kbps=(int)tune.cap*1000;
        ve_text_boost=tune.qp;
    }
    struct enhancement *extra=session ? side_start(tune) : NULL;
#endif
    if(session) live_set_rt();
    Encoder *enc=ve_create_parts(W,H,265,kbps,60,(((H+31)/32)+1)/2);
    uint8_t *out=malloc(FULL);
    CHECK(enc && out);
    if(refresh) { refresh_roi(enc,704); puts("refresh 704 18"); }
    wire=local ? -1 : native_connect();
    int dma=-1, fd=start_wrap(node,&dma);
    CHECK(dma>=0);
    if(session) CHECK(!ve_pin(enc,dma,FULL));
    usleep(180000);
#ifdef VE_ADAPTIVE
    if(extra) send(extra->sock,"G",1,MSG_NOSIGNAL);
#endif
    pthread_t watcher;
    if(local) {
        setvbuf(stdout,NULL,_IOLBF,0);
        isp_watch=1;
        CHECK(!pthread_create(&watcher,NULL,report_live,NULL));
    }
    struct live_rate live={.fd=-1};
    if(session) rate_open(&live,kbps,enc);
    unsigned prev=0;
    uint64_t previous_sof=0;
    unsigned active_mode=variant;
    uint64_t total=0, gaps=0, early=0;
    int ended=0;
    for(uint64_t i=0;session || i<(uint64_t)frames;i++) {
        if(live_stop) ended=1;
        int force=live.refresh;
        live.refresh=0;
        if(!local && !ended) {
            uint8_t cmd[64];
            ssize_t got=recv(wire,cmd,sizeof(cmd),MSG_DONTWAIT);
            if(got>0) force=1;
            else if(!got || (errno!=EINTR && errno!=EAGAIN)) ended=1;
            if(ended) wire=-1;
        }
#ifdef VE_NPU_ROI
        if(extra && !refresh) {
            unsigned boxes=text_install(enc,extra->regions,&extra->text,ns(),-6);
            extra->boxes+=boxes;
            extra->frames++;
            extra->used+=!!boxes;
        }
#endif
#ifdef VE_ISP_SCHEDULE
        uint64_t decision=ns();
#endif
        unsigned selected=live_mode(variant,previous_sof);
        if(selected!=active_mode) {
            CHECK(!ioctl(gate,RM10_VARIANT,&selected));
            active_mode=selected;
        }
#ifdef VE_ISP_SCHEDULE
        uint64_t bind=ns();
#endif
        bind_input(RM10_OBSERVE,dma,-1,ended || (!session && i+1==(uint64_t)frames));
        int imported=0;
        struct live_parts parts={.previous=prev};
        int n=ve_frame_parts(enc,NULL,FULL,out,FULL,force,dma,&imported,live_prefix,&parts);
        int64_t end=ns();
        struct rm10_live x;
        struct rm10_meter r;
        if(n<=6 || !imported) {
            struct rm10_ids ids={0};
            // The HAL may return an empty packet on a withheld start.
            // errno after ve_frame_parts is not an ioctl result.
            if(session && prev && !ended && imported && n<0 && !parts.prefix.n &&
               isp_refused_before_start(gate,selected,&ids)) {
                fprintf(stderr,"DVBM start refused last=%u mode=%u isp=%08x ctrl=%08x\n",
                        prev,selected,ids.isp,ids.ctrl);
                // No bitstream to forward. Leave teardown to process exit as
                // for other HAL failures. The supervisor owns route cleanup.
                exit(76);
            }
            fprintf(stderr,"DVBM encode failed last=%u mode=%u bytes=%d imported=%d\n",
                    prev,selected,n,imported);
            exit(1);
        }
        CHECK(!ioctl(gate,RM10_LIVE,&x));
        for(int j=0; j<12 && !x.fe; j++) {
            usleep(50);
            CHECK(!ioctl(gate,RM10_LIVE,&x));
        }
        CHECK(!ioctl(gate,RM10_END,&r));
#ifdef VE_ISP_SCHEDULE
        if(trace_video) {
            printf("a %u %u %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64
                   " %" PRIu64 " %" PRIu64 " %" PRIu64 " %u %u %u %u %u\n",
                   x.seq,selected,decision,bind,enc->put_ns,enc->returned_ns,
                   enc->first_ns,enc->callback_ns,enc->final_ns,x.frame,x.launch,x.slot,
                   r.errors,(unsigned)(parts.prefix.n!=0));
            if(r.errors) {
                fprintf(stderr,"schedule fault seq=%u last=%u mode=%u age_us=%llu put_us=%llu sof_us=%llu held_prefix=%u\n",
                    x.seq,prev,selected,(unsigned long long)((previous_sof ? (decision-previous_sof)/1000 : 0)),
                    (unsigned long long)((previous_sof ? (enc->put_ns-previous_sof)/1000 : 0)),
                    (unsigned long long)((previous_sof ? (x.sof-previous_sof)/1000 : 0)),(unsigned)!parts.prefix.n);
                fflush(stdout);
            }
        }
#endif
        CHECK(x.sof && x.fe && x.seq>prev && x.cfg==0x33 && x.launch && x.launch<=544);
        CHECK((x.actual & 0xffefff)==(0xd2100 | x.frame));
        if(r.starts!=1 || r.held || r.unblock || r.errors || !(r.irq&1)) {
            fprintf(stderr,"live fault seq=%u last=%u frame=%u line=%u slot=%u "
                    "starts=%u irq=%08x errors=%08x final=%08x ctrl=%08x mid=%08x src=%08x\n",
                    x.seq,prev,x.frame,x.launch,x.slot,r.starts,r.irq,r.errors,
                    x.final,x.irq_ctrl,x.mid_isp,x.mid_src);
            // ST_ENC[20] alone after a skipped picture. Discard the job.
            // Only a complete new qualification after disconnect may rearm.
            int rc=(session && prev && x.seq-prev>1 && r.starts==1 && !r.held &&
                !r.unblock && (r.irq&1) && r.errors==(1u<<20)) ? 75 : 1;
            if(local) {
                isp_watch=0;
                pthread_join(watcher,NULL);
            }
            live_cleanup(&live,enc,
#ifdef VE_ADAPTIVE
                         extra,
#endif
                         dma,fd,out,wire);
            exit(rc);
        }
        CHECK(x.sof<=r.start && r.start<x.fe && r.finish>r.start && r.finish<=(uint64_t)end);
        CHECK(!parts.prefix.n || (uint64_t)parts.prefix.sof==x.sof);
        if(prev) gaps+=x.seq-prev-1;
        prev=x.seq;
        previous_sof=x.sof;
        if(ended) break;
        int key=!memcmp(out,sc,4) && out[4]==64;
        CHECK(i || key);
        total++;
        early+=!!parts.prefix.n;
        if(trace_video) {
            printf("w %u %llu 0 %llu 0 %u 0 1\n",x.seq,
                   (unsigned long long)r.start,(unsigned long long)r.finish,r.irq);
            printf("h %u %u %u %u %u %u %u %llu %u %u\n",
                   x.seq,x.frame,x.launch,x.actual,x.final,x.irq_ctrl,x.slot,
                   (unsigned long long)x.slice,x.mid_isp,x.mid_src);
            printf("t %u %llu %llu %llu 0 %llu\n",x.seq,(unsigned long long)x.sof,
                   (unsigned long long)r.start,(unsigned long long)r.start,(unsigned long long)x.fe);
        }
        if(!local) {
#ifdef VE_ADAPTIVE
            n=augment(extra,x.sof,end,out,n,key,live.level!=0);
#endif
            publish(x.seq,x.sof,end,out,n,key,NULL,parts.prefix.n);
            if(wire<0) ended=1;
            else if(live.fd>=0) rate_boundary(&live,enc);
        }
    }
    if(local) {
        isp_watch=0;
        CHECK(!pthread_join(watcher,NULL));
    }
    live_cleanup(&live,enc,
#ifdef VE_ADAPTIVE
                 extra,
#endif
                 dma,fd,out,wire);
    if(session)
        fprintf(stderr,"ISP HEVC kbps=%d frames=%" PRIu64 " split=%" PRIu64 " skipped=%" PRIu64 "\n",
                kbps,total,early,gaps);
    puts("done");
    return 0;
}
