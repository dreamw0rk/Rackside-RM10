// SPDX-License-Identifier: GPL-2.0
// Lab only. One capture, one HEVC rate controller and one client connection.
// Never send the stale snapshot in the shadow-encoder control.
#pragma once
enum { BASE14=0, NEON14=1, SHADOW14=2, NPU14=3, ASYNC_CPU14=4, ASYNC_NPU14=5,
       PUMP15=6, SOLID15=7, MAPPED15=8, INLINE15=9 };
#ifndef CHROMA_PHASES
#define CHROMA_PHASES "01210"
#endif
enum { SECONDS14=12, MAX14=6000 };
static const char phases14[]=CHROMA_PHASES;
typedef struct {
    unsigned mode, index, before, seq, aux, side, pack, enc, late, tagged, matches;
    uint64_t capture,begin,out;
    unsigned rga,run,copy;
} Point14;
static Point14 points14[MAX14];
static uint64_t epoch14;
static unsigned seq14,mode14,phase14,aux14;
static void begin14(uint64_t stamp){
    uint64_t now=au_clock();
    if(!epoch14)epoch14=now;
    unsigned n=(unsigned)((now-epoch14)/(SECONDS14*1000000ull));
    if(n>=sizeof(phases14)-1)n=sizeof(phases14)-2;
    mode14=phases14[n]-'0';
#ifdef RM10_ASYNC444
    CHECK4(mode14>=PUMP15 && mode14<=INLINE15);
#elif defined(CHROMA_NPU)
    CHECK4(mode14<=ASYNC_NPU14);
#else
    CHECK4(mode14<=SHADOW14);
#endif
    if(n!=phase14){
        // No work may cross the boundary between populations.
        if(busy){CHECK4(!pthread_join(thread,NULL));busy=0;}
        cache->bytes=0;
        last_job=0;last_idr=0;announced=0;
        phase14=n;
    }
    CHECK4(frames<MAX14);
    points14[frames]=(Point14){.mode=mode14,.index=n,.seq=seq14,.capture=stamp,.begin=now,
        .before=tagged,.aux=busy};
}
static void end14(uint64_t pack_end,int submitted){
    Point14 *r=&points14[frames];
    r->out=au_clock();
    r->enc=(unsigned)(encode_end4-encode_begin4);
    r->pack=(unsigned)job.pack;
#ifdef CHROMA_NPU
    if(r->mode==NPU14 && r->pack){
        r->rga=np14.meta.rga;r->run=np14.meta.run;r->copy=np14.meta.export_us;
    }
#endif
    r->late=pack_end>encode_end4?(unsigned)(pack_end-encode_end4):0;
    r->tagged=tagged-r->before;
    r->side=submitted;
    r->matches=job.good;
    r->aux|=aux14;
    aux14=submitted;
}
static void dump14(void){
    char line[1600];size_t used=0;
    for(unsigned i=0;i<frames;i++){
        Point14 *r=&points14[i];
        int n=snprintf(line+used,sizeof(line)-used," %u,%u,%u,%llu,%llu,%llu,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
            r->index,r->mode,r->seq,(unsigned long long)r->capture,(unsigned long long)r->begin,
            (unsigned long long)r->out,r->enc,r->pack,r->late,r->aux,r->side,r->tagged,r->matches,r->rga,r->run,r->copy);
        CHECK4(n>0 && (size_t)n<sizeof(line)-used);
        used+=(size_t)n;
        if(i%10==9 || i+1==frames){fprintf(stderr,"c14%s\n",line);used=0;}
    }
}
