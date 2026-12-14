// Single owner on the raw capture thread. No Python or shared-memory raw frames.
#include <arm_neon.h>
#include <pthread.h>
#include <errno.h>
#include <time.h>
#include <semaphore.h>
#include "pipeline.h"
#include "tiles.c"
#include "motion.c"
#include "scroll.h"
#include "venc.c"

enum { SETTLE_US = 96000, BURST_US = 110000, TILE_BUDGET = 12 << 10,
       RECT_BUDGET = 48 << 10,
       FRAME_US = 16667, ENTER_MOTION = 7, HOLD_MOTION = 4 };

static uint64_t encode_clock(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000 + t.tv_nsec/1000;
}
// Each lane owns a disjoint group of 16-row CRC stripes and one Zstd context.
// Source and previous frame stay immutable until both helpers have finished.
enum { LANES = 3, MAP_BYTES = (2560/32)*45 };
typedef struct {
    Pipeline *owner;
    int start, end, left, right, changed_rows, stride, live, stop;
    const byte *input;
    ZSTD_CCtx *ctx;
    byte *output;
    size_t compressed;
    byte dirty[MAP_BYTES];
    pthread_t thread;
    sem_t ready, done;
} Lane;

struct Pipeline {
    Lane lane[LANES];
    Codec *tiles;
    Encoder *video;
    byte *cur, *prev;
    byte dirty[MAP_BYTES];
    byte rows[2160], lag[2160];
    uint32_t shift[4][256], sums[2160/16];
    int left, right, changed_rows;
    int started, moving, overruns, streak;
    uint32_t seq;
    uint64_t moving_at, last_change, pressure_until;
};

void hy_free(Pipeline *s) {
    if (!s) return;
    for (int i=0;i<LANES;i++) {
        Lane *l=&s->lane[i];
        if (l->live) {
            l->stop=1;
            sem_post(&l->ready);
            pthread_join(l->thread,NULL);
            sem_destroy(&l->ready);
            sem_destroy(&l->done);
        }
        ZSTD_freeCCtx(l->ctx);
    }
    ve_free(s->video);
    nt_free(s->tiles);
    free(s->cur);
    free(s->prev);
    free(s);
}

static void *helper(void *arg);

Pipeline *hy_create(int w, int h) {
    if (w<128 || h<128 || w>2560 || h>1440 || w%16 || h%2 || !nt_has_crc()) return NULL;
    Pipeline *s = calloc(1,sizeof(*s));
    if (!s) return NULL;
    if (!(s->tiles=nt_create(w,h,32)) || !(s->cur=calloc(1,s->tiles->bytes))
        || !(s->prev=calloc(1,s->tiles->bytes))) {
        hy_free(s);
        return NULL;
    }
    // CRC(A || B) = shift(CRC(A), len(B)) XOR CRC(B). Build the
    // linear transformation for 16-row stripes using 32 basis vectors.
    for (int i=0;i<4;i++) {
        for (int bit=1;bit<256;bit<<=1) {
            uint32_t basis=(uint32_t)bit<<(8*i);
            uint32_t moved=extend_crc(basis,s->cur,w*16) ^ nt_crc(s->cur,w*16);
            for (int j=0;j<bit;j++) s->shift[i][j+bit]=s->shift[i][j]^moved;
        }
    }
    for (int i=0;i<LANES;i++) {
        Lane *l=&s->lane[i];
        l->owner=s;
        l->start=(h/32*i)*16;
        l->end=i==LANES-1 ? h*3/2 : (h/32*(i+1))*16;
        l->ctx=ZSTD_createCCtx();
        if (!l->ctx) { hy_free(s); return NULL; }
        // On resource exhaustion the owner executes the same job inline.
        if (i && !sem_init(&l->ready,0,0)) {
            if (!sem_init(&l->done,0,0)) {
                if (!pthread_create(&l->thread,NULL,helper,l)) {
                    l->live=1;
                    continue;
                }
                sem_destroy(&l->done);
            }
            sem_destroy(&l->ready);
        }
    }
    return s;
}

// Both slots hold identical bytes except rows touched by the last update.
// Skip writes to an unchanged row when its old copy is already current.
static void scan(Lane *l) {
    Pipeline *s=l->owner;
    int stride=l->stride;
    const byte *src=l->input+l->start*stride;
    int w=s->tiles->w, h=s->tiles->h, cols=(w+31)/32;
    memset(l->dirty,0,sizeof(l->dirty));
    l->left=w; l->right=0; l->changed_rows=0;
    for (int y=l->start; y<l->end; y++,src+=stride) {
        byte *dst=s->cur+y*w;
        const byte *old=s->prev+y*w;
        int different=!s->started || memcmp(src,old,w)!=0;
        s->rows[y]=different;
        if (different || s->lag[y] || s->moving) memcpy(dst,src,w);
        s->lag[y]=different;
        if (!different) continue;
        l->changed_rows++;
        if (!s->started || s->moving) continue;
        // Tight bounds reduce the literal strip on non-tile-aligned scrolls.
        int left=0, right=w;
        while (left+16<=l->left && !vmaxvq_u8(veorq_u8(vld1q_u8(dst+left),vld1q_u8(old+left)))) left+=16;
        while (left<l->left && dst[left]==old[left]) left++;
        while (right-16>=l->right && !vmaxvq_u8(veorq_u8(vld1q_u8(dst+right-16),vld1q_u8(old+right-16)))) right-=16;
        while (right>l->right && dst[right-1]==old[right-1]) right--;
        l->left=left&~1; l->right=(right+1)&~1;
        byte *row=l->dirty+(y<h ? y/32 : (y-h)/16)*cols;
        for (int x=left&~31; x<right; x+=32) {
            if (!row[x/32] && memcmp(dst+x,old+x,span(32,w-x))) {
                row[x/32]=1;
            }
        }
    }
    for (int y=l->start;y+16<=l->end;y+=16) {
        if (s->moving || vmaxvq_u8(vld1q_u8(s->rows+y)))
            s->sums[y/16]=nt_crc(s->cur+y*w,16*w);
    }
}

static void execute(Lane *l) {
    if (!l->output) { scan(l); return; }
    int w=l->owner->tiles->w;
    size_t size=(l->end-l->start)*w;
    l->compressed=ZSTD_compressCCtx(l->ctx,l->output,ZSTD_compressBound(size),
                                   l->owner->cur+l->start*w,size,1);
}

static void await_job(sem_t *sem) {
    while (sem_wait(sem)) if (errno!=EINTR) abort();
}

static void *helper(void *arg) {
    Lane *l=arg;
    for (;;) {
        await_job(&l->ready);
        if (l->stop) return NULL;
        execute(l);
        sem_post(&l->done);
    }
}

static void dispatch(Pipeline *s, const byte *input, int stride, byte *out) {
    for (int i=0;i<LANES;i++) {
        Lane *l=&s->lane[i];
        l->input=input;
        l->stride=stride;
        l->output=out;
        if (out) out+=ZSTD_compressBound((l->end-l->start)*s->tiles->w);
        if (l->live) sem_post(&l->ready);
    }
    for (int i=0;i<LANES;i++) if (!s->lane[i].live) execute(&s->lane[i]);
    for (int i=1;i<LANES;i++) if (s->lane[i].live) await_job(&s->lane[i].done);
}

static int snapshot(Pipeline *s, const byte *src, int stride) {
    dispatch(s,src,stride,NULL);
    s->left=s->tiles->w; s->right=0; s->changed_rows=0;
    for (int i=0;i<LANES;i++) {
        const Lane *l=&s->lane[i];
        if (l->left<s->left) s->left=l->left;
        if (l->right>s->right) s->right=l->right;
        s->changed_rows+=l->changed_rows;
    }
    if (!s->changed_rows || !s->started || s->moving) return !!s->changed_rows;
    int changed=0;
    for (int i=0;i<MAP_BYTES;i++) {
        s->dirty[i]=s->lane[0].dirty[i]|s->lane[1].dirty[i]|s->lane[2].dirty[i];
        changed+=s->dirty[i];
    }
    return changed;
}

// Three ordinary, independently sized Zstd frames. The decoder validates the
// split before writing output. All three fit into MAX_ACCESS even at 1440p.
static int full_key(Pipeline *s, byte *out, int *counts) {
    Codec *c=s->tiles;
    size_t bound=0, used=0;
    for (int i=0;i<LANES;i++)
        bound+=ZSTD_compressBound((s->lane[i].end-s->lane[i].start)*c->w);
    if (bound>MAX_ACCESS-43) return -1;
    dispatch(s,NULL,0,out);
    for (int i=0;i<LANES;i++) {
        Lane *l=&s->lane[i];
        if (ZSTD_isError(l->compressed)) return -1;
        if (i) memmove(out+used,l->output,l->compressed);
        used+=l->compressed;
    }
    counts[0]=((c->w+31)/32)*((c->h+31)/32);
    counts[1]=0;
    counts[2]=c->bytes;
    return used<=nt_bound(c) ? (int)used : -1;
}

static uint32_t checksum(Pipeline *s) {
    const int w=s->tiles->w, rows=s->tiles->h*3/2;
    uint32_t sum=0;
    int y=0;
    for (; y+16<=rows;y+=16) {
        sum=s->sums[y/16] ^ s->shift[0][sum&255] ^ s->shift[1][(sum>>8)&255] ^
            s->shift[2][(sum>>16)&255] ^ s->shift[3][sum>>24];
    }
    return extend_crc(sum,s->cur+y*w,(rows-y)*w);
}

static void le32(byte *p, uint32_t v) { memcpy(p,&v,4); }

static int exact(Pipeline *s, int changed, int key, uint64_t now, byte *p, int n, int plain) {
    Codec *c=s->tiles;
    int counts[3]={1,1,plain};
    if (key) n=full_key(s,p+42,counts);
    else if (!n) n=encode_marked(c,s->cur,s->prev,p+42,counts,s->dirty,changed);
    if (n<=0) return -1;
    s->seq=key ? 1 : s->seq+1;
    memcpy(p,"NVT3",4);
    p[4]=key; p[5]=32;
    put16(p+6,c->w); put16(p+8,c->h);
    put16(p+10,counts[0]); put16(p+12,counts[1]);
    le32(p+14,s->seq); le32(p+18,counts[2]); le32(p+22,n);
    memcpy(p+26,&now,8);
    le32(p+34,checksum(s));
    le32(p+38,extend_crc(nt_crc(p,38),p+42,n));
    return 42+n;
}

static int start_video(Pipeline *s, uint64_t now) {
    if (!s->video) s->video=ve_create(s->tiles->w,s->tiles->h,265,20000,0);
    if (!s->video) return -1;
    s->moving=1;
    s->seq=0;
    s->overruns=0;
    s->pressure_until=0;
    s->moving_at=now;
    return 0;
}

int hy_frame(Pipeline *s, const byte *data, size_t length, int stride, int fd,
             uint64_t now, int request, byte *out, int *key, int *imported) {
    if (!s || !data || !out || !key || !imported) return -1;
    int w=s->tiles->w, h=s->tiles->h;
    if (stride<w || stride>8192 || length<(size_t)stride*h*3/2) return -1;
    *imported=0;
    *key=!s->started || request || s->seq==UINT32_MAX;
    // A difficult previous update arms, but cannot by itself cause, HEVC.
    // Probe the next DMA buffer before copying it. This also catches scrolling
    // in a small panel where the old full-screen threshold was never reached.
    uint64_t begin=encode_clock();
    int pressured=!s->moving && !*key && now<s->pressure_until;
    if ((s->moving || pressured) && fd>=0 && stride==w &&
        nt_motion(data,s->prev,w,h)>=(s->moving ? HOLD_MOTION : ENTER_MOTION)) {
        if (!s->moving) {
            if (start_video(s,now)) return -1;
            *key=1;
        }
        // Only sampled lines are valid until the next independent NV12 key.
        for (int y=4;y<h;y+=16) {
            size_t i=y*w, j=(h+y/2)*w;
            memcpy(s->prev+i,data+i,w);
            memcpy(s->prev+j,data+j,w);
        }
        s->moving_at=s->last_change=now;
        out[0]='H';
        int bytes=ve_frame_dma(s->video,data,s->tiles->bytes,out+1,MAX_ACCESS-1,*key,fd,imported);
        return bytes>0 ? bytes+1 : -1;
    }
    int changed=snapshot(s,data,stride);
    if (!changed && !*key && !s->moving) return 0;
    int sample=s->moving || pressured || (changed*4*1000>=30*((w+15)/16)*(h/16));
    int score=changed && sample && s->started ? nt_motion(s->cur,s->prev,w,h) : 0;
    uint64_t gap=now-s->last_change;
    if (changed) {
        s->streak=score<60 ? 0 : gap<SETTLE_US ? (s->streak<2 ? s->streak+1 : 2) : 1;
        s->last_change=now;
    }
    int rect=0, plain=0;
    int urgent=pressured && score>=ENTER_MOTION;
    if (!urgent && !s->moving && !*key && s->changed_rows>=48 && changed>=16) {
        int dy=vertical(s->tiles,s->cur,s->prev);
        rect=rects(s->tiles,s->cur,s->prev,s->rows,dy,s->left,s->right,out+43,&plain);
    }
    if (s->moving) {
        if (score>=HOLD_MOTION) s->moving_at=now;
        else if (now-s->moving_at>=SETTLE_US) {
            s->moving=0;
            s->streak=0;
            *key=1;
        }
    } else if (urgent || (!*key && !rect && s->streak>=2 && gap<1000000/42)) {
        if (start_video(s,now)) return -1;
        *key=1;
    }
    if (!changed && !*key) return 0;
    int n;
    if (s->moving) {
        out[0]='H';
        n=ve_frame_dma(s->video,s->cur,s->tiles->bytes,out+1,MAX_ACCESS-1,*key,
                       stride==w ? fd : -1,imported);
        s->seq=0;
    } else {
        out[0]='N';
        n=exact(s,changed,*key,now,out+1,rect,plain);
        // Do not penalise a single slow key or a small cursor delta. Give
        // compact CopyRect runs a second chance after a scheduler hiccup.
        int substantial=!*key && changed>=16 && s->changed_rows>=48;
        int slow=substantial && encode_clock()-begin>FRAME_US;
        s->overruns=slow && gap<BURST_US ? (s->overruns<2 ? s->overruns+1 : 2) : slow;
        if (substantial && (n>=(rect ? RECT_BUDGET : TILE_BUDGET) ||
                            (!rect && slow) || s->overruns>=2))
            s->pressure_until=now+BURST_US;
        if (*key) s->pressure_until=0;
    }
    if (n<=0) return -1;
    byte *swap=s->cur; s->cur=s->prev; s->prev=swap;
    s->started=1;
    return n+1;
}
