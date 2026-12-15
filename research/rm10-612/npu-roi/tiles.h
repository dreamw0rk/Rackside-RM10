// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

enum { NX=72, NY=45, MAX_BOX=8, IN_W=1152, IN_H=720, PIX=IN_W*IN_H };
struct box { uint16_t x,y,w,h; };
struct text_map {
    int64_t sof;
    uint32_t infer_us, count;
    struct box box[MAX_BOX];
};

// Score dense tile groups with a summed-area table. Combine similar
// neighbouring rows into rectangles. Prefer dense bands and bound coverage.
static inline void text_select(const float *logits,struct text_map *m) {
    int prefix[NY+1][NX+1];
    uint8_t used[NY][NX]={0};
    m->count=0;
    for(unsigned i=0;i<NX*NY;i++) if(!isfinite(logits[i])) return;
    for(int n=0;n<MAX_BOX;n++) {
        memset(prefix[0],0,sizeof(prefix[0]));
        for(int y=0;y<NY;y++) {
            int sum=0;
            prefix[y+1][0]=0;
            for(int x=0;x<NX;x++) {
                float v=logits[y*NX+x];
                sum+=used[y][x]?-1000:(v>0.5f?3:(v>-0.6f?0:-2));
                prefix[y+1][x+1]=prefix[y][x+1]+sum;
            }
        }
        int best=14,x0=0,x1=0,y0=0,y1=0;
        for(int y=0;y<NY;y++) for(int x=0;x<NX;x++)
            for(int b=y+1;b<=NY && b<=y+5;b++)
                for(int r=x+3;r<=NX && r<=x+16;r++) {
                    int score=prefix[b][r]-prefix[b][x]-prefix[y][r]+prefix[y][x];
                    if(score>best) {best=score;x0=x;x1=r;y0=y;y1=b;}
                }
        if(!x1) break;
        m->box[m->count++]=(struct box){x0*32,y0*32,(x1-x0)*32,(y1-y0)*32};
        for(int y=y0;y<y1;y++) memset(used[y]+x0,1,x1-x0);
    }
}

static inline int text_valid(const struct text_map *m,int64_t now) {
    if(!m->sof || m->sof>now || m->sof<now-220000000LL || m->count>MAX_BOX) return 0;
    for(uint32_t i=0;i<m->count;i++) {
        struct box a=m->box[i];
        if(!a.w || !a.h || a.w>512 || a.h>160 || a.x+a.w>2304 || a.y+a.h>1440 ||
           ((a.x|a.y|a.w|a.h)&31)) return 0;
        for(uint32_t j=0;j<i;j++) {
            struct box b=m->box[j];
            if(a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h) return 0;
        }
    }
    return 1;
}
