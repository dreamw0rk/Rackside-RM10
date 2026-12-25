// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
// 1080p or 2304x1440 SDR. One ordinary 4:2:0 image plus three Haar differences per
// component per 2x2 block. Neither input requires a 4:4:4 hardware codec.
#pragma once
#include <stdint.h>
#include <string.h>
#include <arm_neon.h>
#ifdef RM10_WIDE444
enum { FW4=2304,FH4=1440 };
#else
enum { FW4=1920,FH4=1080 };
#endif
enum { FP4=FW4*FH4, FN4=FP4*3/2,
       TW4=64,TH4=32,NX4=FW4/TW4,NY4=(FH4+TH4-1)/TH4,NT4=NX4*NY4, NM4=(NT4+7)/8 };
_Static_assert(FW4%TW4==0 && TW4%32==0 && FH4%2==0 && TH4%2==0,"tile geometry");
static inline int rows4(int top){return top+TH4>FH4?FH4-top:TH4;}
// Unsigned inputs. Q8 BT.709, nominal video range. Use a 16-bit bias for
// chroma before subtracting to keep all intermediate results unsigned.
static inline uint8x8_t matrix4(uint8x8_t r,uint8x8_t g,uint8x8_t b,int yuv,int direct){
    uint16x8_t s;
    if(!yuv){
        s=vmlal_u8(vmull_u8(r,vdup_n_u8(47)),g,vdup_n_u8(157));
        return vadd_u8(vdup_n_u8(16),vrshrn_n_u16(vmlal_u8(s,b,vdup_n_u8(16)),8));
    }
    s=vmlal_u8(vdupq_n_u16(32768),yuv==1?b:r,vdup_n_u8(112));
    s=vmlsl_u8(s,g,vdup_n_u8(yuv==1?87:102));
    return vrshrn_n_u16(vmlsl_u8(s,yuv==1?r:b,vdup_n_u8(yuv==1?(direct?26:25):10)),8);
}
static inline uint8x16_t color4(uint8x16x3_t p,int mode,int direct){
#define HALF4(f) matrix4(f(p.val[0]),f(p.val[1]),f(p.val[2]),mode,direct)
    return vcombine_u8(HALF4(vget_low_u8),HALF4(vget_high_u8));
#undef HALF4
}
static inline uint8x16_t diff4(uint8x16_t a,uint8x16_t b){
    return veorq_u8(vhsubq_u8(a,b),vdupq_n_u8(128));
}
// Partition by complete tile rows so no two workers touch the same flag.
static inline void stripe4(const uint8_t *restrict rgb,uint8_t *restrict base,
        uint8_t *restrict side,const uint8_t *restrict ref,uint8_t *restrict dirty,int first,int limit){
    for(int y=first;y<limit;y+=2) for(int x=0;x<FW4;x+=32){
        uint8x16_t mismatch=vdupq_n_u8(0);
        uint8x16x3_t p[2][2];
        for(int i=0;i<2;i++)for(int j=0;j<2;j++){
            int off=(y+i)*FW4+x+16*j;
            p[i][j]=vld3q_u8(rgb+3*off);
            if(base)vst1q_u8(base+off,color4(p[i][j],0,0));
        }
        uint8x16x2_t mean={0},v={0};
        for(int c=0;c<2;c++){
            uint8x16_t row[2];
            for(int i=0;i<2;i++){
                uint8x16_t l=color4(p[i][0],c+1,!base),r=color4(p[i][1],c+1,!base);
                uint8x16_t even=vuzp1q_u8(l,r),odd=vuzp2q_u8(l,r);
                row[i]=vrhaddq_u8(even,odd);
                int off=(y+i)*FW4+c*FW4/2+x/2;
                uint8x16_t h=diff4(even,odd);
                if(ref)mismatch=vorrq_u8(mismatch,veorq_u8(h,vld1q_u8(ref+off)));
                if(side)vst1q_u8(side+off,h);
            }
            mean.val[c]=vrhaddq_u8(row[0],row[1]);
            v.val[c]=diff4(row[0],row[1]);
        }
        if(base)vst2q_u8(base+FP4+y/2*FW4+x,mean);
        int off=FP4+y/2*FW4+x;
        if(side)vst2q_u8(side+off,v);
        if(ref){
            uint8x16x2_t prev=vld2q_u8(ref+off);
            for(int k=0;k<2;k++)mismatch=vorrq_u8(mismatch,veorq_u8(v.val[k],prev.val[k]));
            dirty[y/TH4*NX4+x/TW4]|=vmaxvq_u8(mismatch);
        }
    }
}
static inline void pack4(const uint8_t *rgb,uint8_t *base,uint8_t *side){
    stripe4(rgb,base,side,NULL,NULL,0,FH4);
}
static inline uint8x16_t adjust4(uint8x16_t avg,uint8x16_t delta,int sub){
    const uint8x16_t sign=vdupq_n_u8(128);
    int8x16_t a=vreinterpretq_s8_u8(veorq_u8(avg,sign));
    int8x16_t d=vreinterpretq_s8_u8(veorq_u8(delta,sign));
    return veorq_u8(vreinterpretq_u8_s8(sub?vqsubq_s8(a,d):vqaddq_s8(a,d)),sign);
}
// A skipped tile is an exact nearest-neighbor expansion of the decoded base UV.
static inline unsigned join4(const uint8_t *uv,size_t us,const uint8_t *sy,size_t ys,
        const uint8_t *sc,size_t cs,uint8_t *out,size_t os,const uint8_t *mask){
    unsigned applied=0;
    for(int t=0;t<NT4;t++){
        int top=t/NX4*TH4,left=t%NX4*TW4,on=(mask[t>>3]>>(t&7))&1;
        applied+=on;
        for(int y=top;y<top+rows4(top);y+=2) for(int x=left;x<left+TW4;x+=32){
            uint8x16x2_t avg=vld2q_u8(uv+y/2*us+x),v;
            if(on) v=vld2q_u8(sc+y/2*cs+x);
            for(int i=0;i<2;i++){
                uint8x16x4_t pairs={0};
                for(int c=0;c<2;c++){
                    uint8x16_t a=avg.val[c];
                    if(on){
                        a=adjust4(a,v.val[c],i);
                        uint8x16_t h=vld1q_u8(sy+(y+i)*ys+c*FW4/2+x/2);
                        pairs.val[c]=adjust4(a,h,0);
                        pairs.val[c+2]=adjust4(a,h,1);
                    }else pairs.val[c]=pairs.val[c+2]=a;
                }
                vst4q_u8(out+(y+i)*os+2*x,pairs);
            }
        }
    }
    return applied;
}
