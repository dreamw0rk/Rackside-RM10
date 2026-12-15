// SPDX-License-Identifier: GPL-2.0
// Narrow Annex B adapter for the measured RM10 MPP profile. Not a general
// bitstream parser. Two independent IDR_W_RADL slices, never predicted pictures.
#ifndef RM10_IDR_PAIR_H
#define RM10_IDR_PAIR_H
#include <stdint.h>
#include <sys/uio.h>
#include <string.h>

// Parameter sets (without start codes) from the synthetic 60 Mbps / 60 Hz
// encoder trial. The PPS disables filtering across slices. CTB size 32,
// dependent slices, tiles and WPP off. Reject a different profile.
static const uint8_t ps_full[] = {
    0x40,0x01,0x0c,0x01,0xff,0xff,0x01,0x60,0x00,0x00,0x03,0x00,
    0x80,0x00,0x00,0x03,0x00,0x00,0x03,0x00,0x96,0xbc,0x09,
    0x42,0x01,0x01,0x01,0x60,0x00,0x00,0x03,0x00,0x80,0x00,0x00,
    0x03,0x00,0x00,0x03,0x00,0x96,0xa0,0x01,0x20,0x20,0x05,0xa1,
    0x63,0x6f,0xb9,0x32,0x98,0x04,0x00,0x00,0x03,0x00,0x04,0x00,
    0x00,0x03,0x00,0xf0,0x20,
    0x44,0x01,0xc0,0xf3,0xc0,0x4d,0x90,
};
// NAL sizes [23, 41, 7]
static const uint8_t ps_upper[] = {
    0x40,0x01,0x0c,0x01,0xff,0xff,0x01,0x60,0x00,0x00,0x03,0x00,
    0x80,0x00,0x00,0x03,0x00,0x00,0x03,0x00,0x78,0xbc,0x09,
    0x42,0x01,0x01,0x01,0x60,0x00,0x00,0x03,0x00,0x80,0x00,0x00,
    0x03,0x00,0x00,0x03,0x00,0x78,0xa0,0x01,0x20,0x20,0x1c,0x16,
    0x36,0xfb,0x93,0x29,0x80,0x40,0x00,0x00,0x03,0x00,0x40,0x00,
    0x00,0x0f,0x02,
    0x44,0x01,0xc0,0xf3,0xc0,0x4d,0x90,
};
// NAL sizes [23, 39, 7]
static const uint8_t ps_lower[] = {
    0x40,0x01,0x0c,0x01,0xff,0xff,0x01,0x60,0x00,0x00,0x03,0x00,
    0x80,0x00,0x00,0x03,0x00,0x00,0x03,0x00,0x96,0xbc,0x09,
    0x42,0x01,0x01,0x01,0x60,0x00,0x00,0x03,0x00,0x80,0x00,0x00,
    0x03,0x00,0x00,0x03,0x00,0x96,0xa0,0x01,0x20,0x20,0x0f,0x85,
    0x8d,0xbe,0xe4,0xca,0x60,0x10,0x00,0x00,0x03,0x00,0x10,0x00,
    0x00,0x03,0x03,0xc0,0x80,
    0x44,0x01,0xc0,0xf3,0xc0,0x4d,0x90,
};
// NAL sizes [23, 41, 7]

static const uint8_t sc[] = {0,0,0,1};
static size_t idr_start(const uint8_t *p, size_t n) {
    const uint8_t *end=p+n;
    if (n<3) return n;
    const uint8_t *q=p+2;
    while (q<end && (q=memchr(q,1,(size_t)(end-q)))!=NULL) {
        if (!q[-1] && !q[-2]) return q-p-(q>p+2 && !q[-3]?3:2);
        ++q;
    }
    return n;
}
static unsigned idr_bit(const uint8_t *p, unsigned i) {
    return (p[i/8]>>(7-i%8))&1;
}
// Match the three PSs in order. Drop MPP prefix SEI, require one final
// IDR with PPS 0, slice_type I, SAO Y/CbCr, se(v) QP and byte_alignment().
static int idr_body(const uint8_t **pp,size_t *len,const uint8_t *ps,
                    size_t pslen,unsigned *syntax) {
    const uint8_t *p=*pp;
    size_t n=*len, sizes[]={23,pslen-30,7};
    for (unsigned i=0;i<3;i++) {
        size_t k=sizes[i];
        if (n<4+k || memcmp(p,sc,4) || memcmp(p+4,ps,k)) return 0;
        p+=4+k; n-=4+k; ps+=k;
    }
    while (n>=6) {
        unsigned skip=!memcmp(p,sc,4)?4:3;
        if (memcmp(p,sc+4-skip,skip)) return 0;
        p+=skip; n-=skip;
        if (p[0]!=78 || p[1]!=1) break;
        size_t k=idr_start(p,n);
        p+=k; n-=k;
    }
    if (n<5 || p[0]!=38 || p[1]!=1 || p[2]!=0xaf || idr_start(p,n)!=n) return 0;
    unsigned z=0;
    while (z<6 && !idr_bit(p+3,z)) z++;
    if (z==6) return 0;
    unsigned bits=8+2*z+1;
    if (n<=2+(bits+8)/8 || !idr_bit(p+2,bits)) return 0;
    for (unsigned i=bits+1;i%8;i++) if (idr_bit(p+2,i)) return 0;
    *pp=p; *len=n; *syntax=bits;
    return 1;
}
// Output and both inputs must be disjoint. Create one access unit with a
// single set of full-height headers. The lower slice begins at CTB 14*72.
// ceil(log2(45*72)) = 12 address bits. 0x26 01 and alignment stop bit
// isolate the new header from emulation prevention in the CABAC bytes.
struct idr_parts {
    uint8_t prefix[sizeof(ps_full)+16],header[11];
    struct iovec vec[4];
};
static inline size_t idr_parts(struct idr_parts *parts,size_t cap,const uint8_t *a,size_t na,
                       const uint8_t *b,size_t nb) {
    unsigned bits;
    if (!idr_body(&a,&na,ps_upper,sizeof(ps_upper),&bits) ||
        !idr_body(&b,&nb,ps_lower,sizeof(ps_lower),&bits)) return 0;
    uint8_t head[4+2+5]={0,0,0,1,38,1};
    unsigned stop=bits+12;
    for (unsigned i=0;i<=stop;i++) {
        unsigned bit=i==0?0:i<3?idr_bit(b+2,i):
            i<15?(1008u>>(14-i))&1:idr_bit(b+2,i-12);
        head[6+i/8]|=bit<<(7-i%8);
    }
    size_t skip=2+(bits+8)/8, nh=6+(stop+8)/8;
    if (na>cap || nb>cap-na || cap-na-nb<sizeof(ps_full)+16+nh-skip) return 0;
    size_t sizes[]={23,41,7}, pos=0;
    uint8_t *out=parts->prefix;
    for (int i=0;i<3;i++) {
        memcpy(out,sc,4); out+=4;
        memcpy(out,ps_full+pos,sizes[i]); out+=sizes[i]; pos+=sizes[i];
    }
    memcpy(out,sc,4);
    memcpy(parts->header,head,nh);
    parts->vec[0]=(struct iovec){parts->prefix,sizeof(parts->prefix)};
    parts->vec[1]=(struct iovec){(void *)a,na};
    parts->vec[2]=(struct iovec){parts->header,nh};
    parts->vec[3]=(struct iovec){(void *)(b+skip),nb-skip};
    return sizeof(ps_full)+16+na+nh+nb-skip;
}
static inline size_t idr_pair(uint8_t *out,size_t cap,const uint8_t *a,size_t na,
                              const uint8_t *b,size_t nb) {
    struct idr_parts parts;
    size_t len=idr_parts(&parts,cap,a,na,b,nb);
    if (len) for (int i=0;i<4;i++) {
        memcpy(out,parts.vec[i].iov_base,parts.vec[i].iov_len);
        out+=parts.vec[i].iov_len;
    }
    return len;
}
#endif
