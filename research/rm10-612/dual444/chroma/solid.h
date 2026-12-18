// SPDX-License-Identifier: GPL-2.0
// One byte per scanline segment. Zero always means compare the original bytes.
// An entry is promoted only after proving *all* 64 pixels share the same RGB.
// The dictionary is private to the retained slot, and immutable after publication.
#pragma once
#include "string.h"
#include <arm_neon.h>
_Static_assert(TW4==64 && FW4%TW4==0,"192-byte aligned RGB segments");
typedef struct {
    uint8_t id[FH4*NX4];
    _Alignas(64) uint8_t pattern[256][64];
    unsigned solid;
} Solid15;
static inline uint8x16_t group15(const uint8_t *p,uint8x16_t a,uint8x16_t b,uint8x16_t c){
    return vorrq_u8(veorq_u8(vld1q_u8(p),a),
        vorrq_u8(veorq_u8(vld1q_u8(p+16),b),veorq_u8(vld1q_u8(p+32),c)));
}
static inline int equal15(const uint8_t *p,const uint8_t *pattern){
    uint8x16_t a=vld1q_u8(pattern),b=vld1q_u8(pattern+16),c=vld1q_u8(pattern+32);
    uint8x16_t lo=vorrq_u8(group15(p,a,b,c),group15(p+48,a,b,c));
    uint8x16_t hi=vorrq_u8(group15(p+96,a,b,c),group15(p+144,a,b,c));
    return !vmaxvq_u8(vorrq_u8(lo,hi));
}
static void index15(Solid15 *s,const uint8_t *rgb,int first,int end){
    for(int i=first*NX4;i<end*NX4;i++){
        const uint8_t *p=rgb+i*192;
        s->id[i]=0;
        if(memcmp(p,p+189,3))continue;
        unsigned key=1+((p[0]*31u+p[1]*53u+p[2]*79u)%255);
        uint8_t *pat=s->pattern[key];
        if(!pat[48]){
            for(int j=0;j<48;j+=3)memcpy(pat+j,p,3);
            pat[48]=1;
        }
        // Hash collisions are safe. A different RGB triplet never matches.
        if(equal15(p,pat)){s->id[i]=(uint8_t)key;s->solid++;}
    }
}
static void match15(const Solid15 *s,const uint8_t *rgb,const uint8_t *ref,
                    uint8_t *dirty,int first,int end){
    for(int y=first;y<end;y++){
        uint8_t *row=dirty+y/TH4*NX4;
        for(int x=0;x<NX4;x++){
            if(row[x])continue;
            int i=y*NX4+x;
            const uint8_t *p=rgb+i*192;
            unsigned k=s->id[i];
            row[x]=k?!equal15(p,s->pattern[k]):!!memcmp(p,ref+i*192,192);
        }
    }
}
