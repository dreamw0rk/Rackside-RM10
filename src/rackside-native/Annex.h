// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

// Common Moonlight case: four-byte prefixes and consecutive slices. Keep
// the original fragment assembly as the CoreMedia owner. VCL payloads
// never move. A 3-byte prefix or interleaved non-VCL NAL uses a separate
// length-prefixed output. Parameter sets remain valid until configure().
typedef struct {
    const uint8_t *ps[3];
    size_t sizes[3],offset,length;
    unsigned slices;
    bool suffix,compact;
} Nals;
static inline size_t findStart(const uint8_t *p,size_t n,size_t i) {
    while (i+3<n) {
        const uint8_t *z=memchr(p+i,0,n-i-3);
        if (!z) return n;
        i=z-p;
        if (!z[1] && (z[2]==1 || (!z[2] && z[3]==1))) return i;
        ++i;
    }
    return n;
}
static bool inspectAU(const uint8_t *p,size_t n,Nals *a) {
    if (!p || n<6 || n>8388608) return false;
    *a=(Nals){.compact=true};
    for (size_t i=findStart(p,n,0);i<n;) {
        size_t start=i+(p[i+2]==1?3:4);
        if (start+2>n) return false;
        size_t next=findStart(p,n,start+2);
        int type=(p[start]>>1)&63;
        if (type>=32 && type<=34) {
            a->ps[type-32]=p+start;
            a->sizes[type-32]=next-start;
        } else if (type==40) a->suffix=true;
        else if (type<32) {
            if (!a->slices) a->offset=i;
            if (i!=a->offset+a->length || start-i!=4) a->compact=false;
            a->length+=next-start+4;
            if (++a->slices>8192) return false;
        }
        i=next;
    }
    return a->slices>0;
}
// Return the allocation to keep. The caller owns the original even if
// conversion fails. Do not scan padding twice on the single-slice path.
static uint8_t *packAU(uint8_t *p,size_t n,Nals *a) {
    uint8_t *out=a->compact ? p+a->offset : malloc(a->length);
    if (!out) return NULL;
    size_t copied=0;
    if (a->compact && a->slices==1) {
        uint32_t be=htonl((uint32_t)(a->length-4));
        memcpy(out,&be,4);
        return p;
    }
    for (size_t i=a->offset; i<n && copied<a->length;) {
        size_t start=i+(p[i+2]==1?3:4);
        size_t next=findStart(p,n,start+2);
        if (((p[start]>>1)&63)<32) {
            size_t size=next-start;
            uint32_t be=htonl((uint32_t)size);
            memcpy(out+copied,&be,4);
            if (!a->compact) memcpy(out+copied+4,p+start,size);
            copied+=size+4;
        }
        i=next;
    }
    if (!a->compact) a->offset=0;
    return a->compact?p:out;
}
static inline bool packAUBuffer(const uint8_t *p,size_t n,Nals *a,uint8_t *out) {
    if (!p || !a || !out || !a->length) return false;
    size_t copied=0;
    for (size_t i=a->offset; i<n && copied<a->length;) {
        size_t start=i+(p[i+2]==1?3:4);
        size_t next=findStart(p,n,start+2);
        if (((p[start]>>1)&63)<32) {
            size_t size=next-start;
            if (size+4>a->length-copied) return false;
            uint32_t be=htonl((uint32_t)size);
            memcpy(out+copied,&be,4);
            memcpy(out+copied+4,p+start,size);
            copied+=size+4;
        }
        i=next;
    }
    if (copied!=a->length) return false;
    a->offset=0;
    return true;
}
