// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
// HEVC suffix SEI, user_data_unregistered. All sizes before escaping.
// One independent detail IDR, or just its generation for an unchanged frame.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
enum { DETAIL_LIMIT=114688, SEI_LIMIT=180224 };
static const uint8_t detail_id[16]={0x32,0x45,0xc5,0x73,0x71,0xb6,0x42,0x83,
                                    0x9a,0xa6,0x31,0x32,0x32,0x48,0x56,0x01};
enum { GRID_X=64, GRID_Y=32,
#ifdef RM10_MAIN_GEOMETRY
       GRID_COLS=(W+63)/64, GRID_ROWS=(H+31)/32,
#else
       GRID_COLS=36, GRID_ROWS=45,
#endif
       GRID_COUNT=GRID_COLS*GRID_ROWS, GRID_BYTES=(GRID_COUNT+7)/8 };
// v2 is the original grid. Reserve v3 for Adaptive 4:4:4.
static inline unsigned grid_version(int w,int h) {
    if(w==1920) return h==1080?4:h==1200?5:0;
    return h!=1440?0:w==2304?2:w==2560?6:w==3440?7:0;
}
static inline unsigned grid_padding(unsigned count) {
    return (count&7) ? 255u<<(count&7) : 0;
}
static inline int grid_has(const uint8_t *mask,unsigned i) {
    return (mask[i>>3]>>(i&7))&1;
}
static inline void grid_set(uint8_t *mask,unsigned i,int on) {
    unsigned bit=1u<<(i&7);
    mask[i>>3]=(mask[i>>3]&~bit)|(on?bit:0);
}
static inline size_t grid_sei_version(uint8_t *out,size_t cap,uint32_t generation,
                                const uint8_t *data,size_t n,const uint8_t *mask,unsigned version) {
    size_t extra=mask?GRID_BYTES:0;
    if(n>DETAIL_LIMIT || (mask && (mask[GRID_BYTES-1]&grid_padding(GRID_COUNT)))) return 0;
    size_t raw=n; n+=extra;
    if(!generation || (raw && !data) || cap<64+n+n/2+(n+20)/255) return 0;
    uint8_t *p=out;
    const uint8_t head[]={0,0,0,1,40<<1,1,5};
    memcpy(p,head,sizeof(head)); p+=sizeof(head);
    size_t sz=20+n;
    while(sz>=255) { *p++=255; sz-=255; }
    *p++=(uint8_t)sz;
    memcpy(p,detail_id,16); p+=16;
    if(mask) p[-1]=(uint8_t)version;
    for(size_t i=0;i<4+n;i++){
        uint8_t b=i<4?(uint8_t)(generation>>(24-8*i)):(i<4+extra ? mask[i-4] : data[i-4-extra]);
        if(b<=3 && !p[-1] && !p[-2]) *p++=3;
        *p++=b;
    }
    *p++=128;
    return (size_t)(p-out);
}
static inline size_t grid_sei(uint8_t *out,size_t cap,uint32_t generation,
                              const uint8_t *data,size_t n,const uint8_t *mask) {
#ifdef RM10_MAIN_GEOMETRY
    return grid_sei_version(out,cap,generation,data,n,mask,grid_version(W,H));
#else
    return grid_sei_version(out,cap,generation,data,n,mask,2);
#endif
}
// Legacy clients accept only the original UUID and never apply a partial update.
static inline size_t detail_sei(uint8_t *out,size_t cap,uint32_t generation,
                                const uint8_t *data,size_t n) {
    return grid_sei(out,cap,generation,data,n,NULL);
}
static inline int read_grid_geometry(const uint8_t *p,size_t len,uint32_t *gen,uint8_t *dst,size_t *size,uint8_t *mask,int *partial,unsigned version,unsigned count) {
    if(!version || !count || count>2430) return 0;
    size_t bytes=(count+7)/8;
    if(len<24 || p[0]!=80 || p[1]!=1 || p[2]!=5) return 0;
    size_t i=3,sz=0;
    while(i<len && p[i]==255 && sz<=DETAIL_LIMIT+20+bytes) { sz+=255; ++i; }
    if(i==len) return 0;
    sz+=p[i++];
    if(sz<20 || sz>=len-i || memcmp(p+i,detail_id,15)) return 0;
    if(version==3 && p[i+15]!=3) return 0;
    size_t extra=p[i+15]==version ? bytes : 0;
    if((!extra && p[i+15]!=1) || (extra && !mask) ||
       sz<20+extra || sz>DETAIL_LIMIT+20+extra) return 0;
    i+=16;
    uint32_t g=0;
    for(size_t j=0;j<sz-16;j++){
        if(i>=len) return 0;
        if(p[i]==3 && !p[i-1] && !p[i-2]) {
            if(++i>=len || p[i]>3) return 0;
        }
        if(j<4) g=(g<<8)|p[i++];
        else if(j<4+extra) mask[j-4]=p[i++];
        else dst[j-4-extra]=p[i++];
    }
    if(!g || i==len || p[i++]!=128) return 0;
    while(i<len) if(p[i++]) return 0;
    if(extra && (mask[bytes-1]&grid_padding(count))) return 0;
    if(partial) *partial=!!extra;
    *gen=g; *size=sz-20-extra;
    return 1;
}
static inline int read_grid_version(const uint8_t *p,size_t len,uint32_t *gen,uint8_t *dst,size_t *size,uint8_t *mask,int *partial,unsigned version) {
    return read_grid_geometry(p,len,gen,dst,size,mask,partial,version,GRID_COUNT);
}
static inline int read_grid(const uint8_t *p,size_t len,uint32_t *gen,uint8_t *dst,size_t *size,uint8_t *mask,int *partial) {
    return read_grid_version(p,len,gen,dst,size,mask,partial,2);
}
static inline int read_detail(const uint8_t *p,size_t len,uint32_t *gen,uint8_t *dst,size_t *size) {
    return read_grid(p,len,gen,dst,size,NULL,NULL);
}
