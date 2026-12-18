// SPDX-License-Identifier: GPL-2.0
#pragma once
#include "link.h"
#include <arm_neon.h>
static struct {
    int sock;
    int16_t factor;
    const int8_t *ptr;
    Result14 meta;
} np14={.sock=-1};
static inline void close14(void){
    if(np14.ptr)munmap((void*)np14.ptr,OUT14);
    if(np14.sock>=0)close(np14.sock);
    np14.sock=-1;np14.ptr=NULL;
}
static inline int open14(void){
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
    if(fd<0)return 0;
    np14.sock=fd;
    struct sockaddr_un addr={.sun_family=AF_UNIX,.sun_path=C14DIR "/chroma.sock"};
    struct timeval to={.tv_sec=2};
    if(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&to,sizeof(to)) ||
        setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&to,sizeof(to)) ||
        connect(fd,(const struct sockaddr*)&addr,sizeof(addr)))return 0;
    Result14 m;
    int out=pass14(fd,0,-1,&m,sizeof(m));
    if(out<0)return 0;
    struct stat st;
    int ok=!fstat(out,&st) && st.st_size==OUT14 && m.rows>0 && m.rows<=HEIGHT14 &&
        !(m.rows%2) && !(HEIGHT14%m.rows) && !m.seq && m.layout==0 &&
        m.zp>=-2 && m.zp<=2 && m.scale>0.80f && m.scale<0.99f;
    np14.ptr=ok?mmap(NULL,OUT14,PROT_READ,MAP_SHARED,out,0):MAP_FAILED;
    close(out);
    if(np14.ptr==MAP_FAILED){np14.ptr=NULL;return 0;}
    np14.factor=(int16_t)(m.scale*32768+0.5f);
    np14.meta=m;
    return 1;
}
static inline int submit14(int input){
    if(np14.sock<0 && !open14())return 0;
    unsigned seq=np14.meta.seq+1;
    if(pass14(np14.sock,1,input,&seq,sizeof(seq)))return 0;
    Result14 m;
    if(recv(np14.sock,&m,sizeof(m),MSG_TRUNC)!=sizeof(m) || m.seq!=seq ||
       m.rows!=np14.meta.rows || m.zp!=np14.meta.zp || m.scale!=np14.meta.scale || m.layout!=0)return 0;
    np14.meta=m;
    return 1;
}
// The convolution computes all chroma and spatial differences. The CPU
// rescales the quantized bytes and maps the six planes into the HEVC layout.
static inline uint8x16_t unpack14(const int8_t *p){
    int8x16_t x=vld1q_s8(p);
    int16x8_t z=vdupq_n_s16(np14.meta.zp);
    int16x8_t a=vqrdmulhq_n_s16(vsubq_s16(vmovl_s8(vget_low_s8(x)),z),np14.factor);
    int16x8_t b=vqrdmulhq_n_s16(vsubq_s16(vmovl_s8(vget_high_s8(x)),z),np14.factor);
    return veorq_u8(vreinterpretq_u8_s8(vcombine_s8(vqmovn_s16(a),vqmovn_s16(b))),vdupq_n_u8(128));
}
static inline void arrange14(uint8_t *side,const uint8_t *ref,uint8_t *dirty,int first,int end){
    int h=np14.meta.rows;
    int plane=h*FW4/4;
    for(int y=first;y<end;y+=2){
        const int8_t *line=np14.ptr+(y/h)*plane*6+(y%h)/2*(FW4/2);
        for(int x=0;x<FW4;x+=32){
            const int8_t *p=line+x/2;
            uint8x16_t mm=vdupq_n_u8(0);
            for(int k=0;k<4;k++){
                uint8x16_t a=unpack14(p+k*plane);
                int off=y*FW4+k*(FW4/2)+x/2;
                if(side)vst1q_u8(side+off,a);
                if(ref)mm=vorrq_u8(mm,veorq_u8(a,vld1q_u8(ref+off)));
            }
            uint8x16x2_t v={{unpack14(p+4*plane),unpack14(p+5*plane)}};
            int off=FP4+y/2*FW4+x;
            if(side)vst2q_u8(side+off,v);
            if(ref){
                uint8x16x2_t q=vld2q_u8(ref+off);
                for(int k=0;k<2;k++)mm=vorrq_u8(mm,veorq_u8(q.val[k],v.val[k]));
                dirty[y/TH4*NX4+x/TW4]|=vmaxvq_u8(mm);
            }
        }
    }
}
