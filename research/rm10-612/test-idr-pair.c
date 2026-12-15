// SPDX-License-Identifier: GPL-2.0
// Host tests of the adapter's framing and rejection paths. The synthetic
// CABAC marker here is deliberately opaque. check_picture.py verifies pixels.
#include "idr-pair.h"
#include <assert.h>
#include <stdio.h>

static size_t fixture(uint8_t *out, const uint8_t *ps, size_t n, unsigned z) {
    size_t k=0;
    const size_t lengths[]={23,n-30,7};
    for (int i=0;i<3;i++) {
        memcpy(out+k,sc,4); k+=4;
        memcpy(out+k,ps,lengths[i]); k+=lengths[i]; ps+=lengths[i];
    }
    memcpy(out+k,sc,4); k+=4;
    out[k++]=38; out[k++]=1; out[k++]=0xaf;
    unsigned code=1u<<z;
    unsigned bits=2*z+2;
    unsigned bytes=(bits+7)/8;
    unsigned field=(2*code+1)<<(bytes*8-bits);
    if (bytes==2) out[k++]=field>>8;
    out[k++]=field;
    out[k++]=0x9a; out[k++]=0x80;
    return k;
}
int main(void) {
    uint8_t a[160],b[160],dst[256];
    size_t na=fixture(a,ps_upper,sizeof(ps_upper),1);
    for (unsigned z=0;z<=5;z++) {
        size_t nb=fixture(b,ps_lower,sizeof(ps_lower),z);
        size_t n=idr_pair(dst,sizeof(dst),a,na,b,nb);
        assert(n && dst[n-2]==0x9a && dst[n-1]==0x80);
        assert(!idr_pair(dst,n-1,a,na,b,nb));
        assert(idr_pair(dst,n,a,na,b,nb)==n);
        const uint8_t *hdr=dst+sizeof(ps_full)+16+(na-sizeof(ps_upper)-16)+6;
        unsigned addr=0;
        for (unsigned bit=3;bit<15;bit++) addr=2*addr+idr_bit(hdr,bit);
        assert(addr==1008 && !idr_bit(hdr,0) && idr_bit(hdr,2));
        for (unsigned bit=0;bit<7+2*z;bit++)
            assert(idr_bit(hdr,15+bit)==idr_bit(b+sizeof(ps_lower)+18,3+bit));
        assert(idr_bit(hdr,21+2*z));
        assert(!idr_pair(dst,sizeof(dst),b,nb,a,na));
        for (size_t i=0;i<nb-1;i++) assert(!idr_pair(dst,sizeof(dst),a,na,b,i));
        memcpy(b+nb,sc,4);
        assert(!idr_pair(dst,sizeof(dst),a,na,b,nb+4));
        b[sizeof(ps_lower)+16]=2;
        assert(!idr_pair(dst,sizeof(dst),a,na,b,nb));
        b[sizeof(ps_lower)+16]=38;
        b[9]^=0x10;
        assert(!idr_pair(dst,sizeof(dst),a,na,b,nb));
    }
    puts("IDR headers, capacity and rejection paths OK");
    return 0;
}
