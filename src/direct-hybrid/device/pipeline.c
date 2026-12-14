// Single owner on the raw capture thread. No Python or shared-memory raw frames.
#include <arm_neon.h>
#include "pipeline.h"
#include "tiles.c"
#include "motion.c"
#include "venc.c"

enum { SETTLE_US = 96000, EXPENSIVE_BYTES = 36 << 10 };
struct Pipeline {
    Codec *tiles;
    Encoder *video;
    byte *cur, *prev;
    byte dirty[(1920/32)*34];
    int started, moving, costly, streak;
    uint32_t seq;
    uint64_t moving_at, last_change;
};

void hy_free(Pipeline *s) {
    if (!s) return;
    ve_free(s->video);
    nt_free(s->tiles);
    free(s->cur);
    free(s->prev);
    free(s);
}

Pipeline *hy_create(int w, int h) {
    if (w<128 || h<128 || w>1920 || h>1080 || w%16 || h%2 || !nt_has_crc()) return NULL;
    Pipeline *s = calloc(1,sizeof(*s));
    if (!s) return NULL;
    if (!(s->tiles=nt_create(w,h,32)) || !(s->cur=malloc(s->tiles->bytes))
        || !(s->prev=calloc(1,s->tiles->bytes))) {
        hy_free(s);
        return NULL;
    }
    return s;
}

// Read the capture mapping once. Compare and snapshot both planes in the same
// pass. Only rows that differ need per-tile checks, while still hot in cache.
static int snapshot(Pipeline *s, const byte *src, int stride) {
    int w=s->tiles->w, h=s->tiles->h, cols=(w+31)/32, changed=0;
    memset(s->dirty,0,sizeof(s->dirty));
    for (int y=0; y<h+h/2; y++,src+=stride) {
        byte *dst = s->cur+y*w;
        const byte *old = s->prev+y*w;
        uint8x16_t diff = vdupq_n_u8(0);
        int x=0;
        for (; x+64<=w; x+=64) {
            uint8x16x4_t a=vld1q_u8_x4(src+x), b=vld1q_u8_x4(old+x);
            vst1q_u8_x4(dst+x,a);
            uint8x16_t d0=vorrq_u8(veorq_u8(a.val[0],b.val[0]),veorq_u8(a.val[1],b.val[1]));
            uint8x16_t d1=vorrq_u8(veorq_u8(a.val[2],b.val[2]),veorq_u8(a.val[3],b.val[3]));
            diff=vorrq_u8(diff,vorrq_u8(d0,d1));
        }
        for (; x<w; x+=16) {
            uint8x16_t a=vld1q_u8(src+x);
            vst1q_u8(dst+x,a);
            diff=vorrq_u8(diff,veorq_u8(a,vld1q_u8(old+x)));
        }
        if (!vmaxvq_u8(diff)) continue;
        if (s->moving || !s->started) { changed=1; continue; }
        byte *row=s->dirty+(y<h ? y/32 : (y-h)/16)*cols;
        for (x=0; x<w; x+=32) {
            if (!row[x/32] && memcmp(dst+x,old+x,span(32,w-x))) {
                row[x/32]=1;
                ++changed;
            }
        }
    }
    return changed;
}

static void le32(byte *p, uint32_t v) { memcpy(p,&v,4); }

static int exact(Pipeline *s, int changed, int key, uint64_t now, byte *p) {
    Codec *c=s->tiles;
    int counts[3];
    int n=encode_marked(c,s->cur,key ? NULL : s->prev,p+42,counts,s->dirty,changed);
    if (n<=0) return -1;
    s->seq=key ? 1 : s->seq+1;
    memcpy(p,"NVT3",4);
    p[4]=key; p[5]=32;
    put16(p+6,c->w); put16(p+8,c->h);
    put16(p+10,counts[0]); put16(p+12,counts[1]);
    le32(p+14,s->seq); le32(p+18,counts[2]); le32(p+22,n);
    memcpy(p+26,&now,8);
    le32(p+34,nt_crc(s->cur,c->bytes));
    le32(p+38,extend_crc(nt_crc(p,38),p+42,n));
    return 42+n;
}

int hy_frame(Pipeline *s, const byte *data, size_t length, int stride, int fd,
             uint64_t now, int request, byte *out, int *key, int *imported) {
    if (!s || !data || !out || !key || !imported) return -1;
    int w=s->tiles->w, h=s->tiles->h;
    if (stride<w || stride>8192 || length<(size_t)stride*h*3/2) return -1;
    *imported=0;
    *key=!s->started || request || s->seq==UINT32_MAX;
    // During continuous HEVC motion the only CPU consumer is the classifier.
    // Copy just its sampled lines. The full NV12 reference is invalid from the
    // first HEVC key onward, so returning to exact mode always snapshots a key.
    if (s->moving && fd>=0 && stride==w && nt_motion(data,s->prev,w,h)>=30) {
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
    int score=changed && s->started ? nt_motion(s->cur,s->prev,w,h) : 0;
    uint64_t gap=now-s->last_change;
    if (changed) {
        s->streak=score<60 ? 0 : gap<SETTLE_US ? (s->streak<2 ? s->streak+1 : 2) : 1;
        s->last_change=now;
    }
    if (s->moving) {
        if (score>=30) s->moving_at=now;
        else if (now-s->moving_at>=SETTLE_US) {
            s->moving=0;
            s->streak=0;
            *key=1;
        }
    } else if (s->streak>=2 && (s->costly>=2 || gap<1000000/42)) {
        if (!s->video) s->video=ve_create(w,h,265,20000,0);
        if (!s->video) return -1;
        s->moving=1;
        s->moving_at=now;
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
        n=exact(s,changed,*key,now,out+1);
        s->costly=(!*key && s->streak && n>EXPENSIVE_BYTES) ? s->costly+1 : 0;
    }
    if (n<=0) return -1;
    byte *swap=s->cur; s->cur=s->prev; s->prev=swap;
    s->started=1;
    return n+1;
}
