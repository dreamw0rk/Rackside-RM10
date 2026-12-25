// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
#pragma once
#include "planes.h"
#include "extension.h"
// Version 3 has a separate UUID. Reuse bounded SEI packing with an
// explicitly zero-padded grid, older clients must ignore both IDRs and tags.
_Static_assert(NM4<=GRID_BYTES && NT4%8==4,"mask geometry");
static inline int valid4(const uint8_t *m){
    if(m[NM4-1]&0xf0)return 0;
    for(unsigned i=NM4;i<GRID_BYTES;i++)if(m[i])return 0;
    for(unsigned i=0;i<NM4;i++)if(m[i])return 1;
    return 0;
}
static inline size_t sei4(uint8_t *out,size_t cap,uint32_t gen,const uint8_t *au,size_t n,const uint8_t *mask){
    if(!gen || gen>=0x40000000u || !mask || !valid4(mask))return 0;
    return grid_sei_version(out,cap,gen,au,n,mask,3);
}
// Include the escaped suffix, its header and the padded grid in the AU
// budget. The scratch buffer may be larger. The base picture always wins.
enum { AU_BUDGET4=170000 };
static inline size_t budget4(uint8_t *out,size_t cap,size_t base,uint32_t gen,
                             const uint8_t *au,size_t n,const uint8_t *mask){
    if(n && (base>=AU_BUDGET4 || n>=AU_BUDGET4-base))return 0;
    size_t extra=sei4(out,cap,gen,au,n,mask);
    if(!extra || extra>cap)return 0;
    return (!n || extra<=AU_BUDGET4-base) ? extra : 0;
}
static inline int read4(const uint8_t *p,size_t len,uint32_t *gen,uint8_t *dst,size_t *n,uint8_t *mask){
    int partial=0;
    if(!mask || !dst || len>SEI_LIMIT ||
       !read_grid_version(p,len,gen,dst,n,mask,&partial,3))return 0;
    return partial && *gen<0x40000000u && valid4(mask);
}
