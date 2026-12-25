// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
// Both HEVC inputs are NV12.
// Main C=ceil((top+bottom)/2). Detail D=floor((top-bottom)/2)+128.
// C+D-128 reconstructs top exactly before compression. C-D+128 has at
// most one code of rounding error. Keep Cb and Cr apart in the auxiliary Y.
#pragma once
#include <arm_neon.h>
#include <stdint.h>
#include <stddef.h>
#ifdef RM10_MAIN_GEOMETRY
enum { AH=H/3, P=W*H };
#else
enum { W = 2304, H = 1440, AH = H/3, P = W*H, PANEL_W = 1200, PANEL_H = 780 };
#endif
_Static_assert(W % 16 == 0 && H % 6 == 0, "residual geometry");

static inline void split_uv(const uint8_t *restrict uv, uint8_t *restrict base,
                            uint8_t *restrict aux) {
    const uint8x16_t sign = vdupq_n_u8(128);
    for (int y=0; y<H/2; ++y) {
        const uint8_t *s = uv + 2*y*W;
        uint8_t *a = aux ? aux+y*W : NULL;
        for (int x=0; x+32<=W; x+=32) {
            uint8x16_t t = vld1q_u8(s+x), b = vld1q_u8(s+W+x);
            uint8x16_t u = vld1q_u8(s+x+16), v = vld1q_u8(s+W+x+16);
            if (base) {
                vst1q_u8(base+y*W+x, vrhaddq_u8(t,b));
                vst1q_u8(base+y*W+x+16, vrhaddq_u8(u,v));
            }
            if (!a) continue;
            uint8x16_t d = veorq_u8(vhsubq_u8(t,b), sign);
            uint8x16_t e = veorq_u8(vhsubq_u8(u,v), sign);
            if (y < AH) {
                vst1q_u8(a+x/2, vuzp1q_u8(d,e));
                vst1q_u8(a+W/2+x/2, vuzp2q_u8(d,e));
            } else {
                vst1q_u8(a+x,d);
                vst1q_u8(a+x+16,e);
            }
        }
        if (W%32) {
            int x=W-16;
            uint8x16_t t=vld1q_u8(s+x), b=vld1q_u8(s+W+x);
            if (base) vst1q_u8(base+y*W+x,vrhaddq_u8(t,b));
            if (!a) continue;
            uint8x16_t d=veorq_u8(vhsubq_u8(t,b),sign);
            if (y<AH) {
                vst1_u8(a+x/2,vget_low_u8(vuzp1q_u8(d,d)));
                vst1_u8(a+W/2+x/2,vget_low_u8(vuzp2q_u8(d,d)));
            } else vst1q_u8(a+x,d);
        }
    }
}

// Decoder NV12 buffers may have distinct row pitches and non-contiguous planes.
static inline void join_uv(const uint8_t *base, size_t bs, const uint8_t *ay, size_t ys,
                           const uint8_t *ac, size_t cs, uint8_t *out) {
    const uint8x16_t sign = vdupq_n_u8(128);
    for (int y=0; y<H/2; ++y) {
        const uint8_t *a = y < AH ? ay+y*ys : ac+(y-AH)*cs;
        for (int x=0; x+32<=W; x+=32) {
            uint8x16_t d[2];
            if (y < AH) {
                uint8x16_t u = vld1q_u8(a+x/2), v = vld1q_u8(a+W/2+x/2);
                d[0]=vzip1q_u8(u,v);
                d[1]=vzip2q_u8(u,v);
            } else {
                d[0]=vld1q_u8(a+x);
                d[1]=vld1q_u8(a+x+16);
            }
            for (int i=0; i<2; i++) {
                int j = x+16*i;
                int8x16_t c = vreinterpretq_s8_u8(veorq_u8(vld1q_u8(base+y*bs+j),sign));
                int8x16_t z = vreinterpretq_s8_u8(veorq_u8(d[i],sign));
                vst1q_u8(out+2*y*W+j, veorq_u8(vreinterpretq_u8_s8(vqaddq_s8(c,z)),sign));
                vst1q_u8(out+(2*y+1)*W+j, veorq_u8(vreinterpretq_u8_s8(vqsubq_s8(c,z)),sign));
            }
        }
        for(int j=W-W%32;j<W;j++) {
            int d=a[y<AH ? (j&1)*W/2+j/2 : j]-128;
            int c=base[y*bs+j];
            out[2*y*W+j]=(uint8_t)(c+d<0?0:c+d>255?255:c+d);
            out[(2*y+1)*W+j]=(uint8_t)(c-d<0?0:c-d>255?255:c-d);
        }
    }
}
