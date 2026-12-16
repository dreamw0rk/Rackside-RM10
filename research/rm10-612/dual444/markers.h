// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <arm_neon.h>
#ifdef RM10_WIDE444
enum { ROW_BYTES=6912, ROWS=1440, RAIL_BYTES=72 };
#else
enum { ROW_BYTES=5760, ROWS=1080, RAIL_BYTES=72 };
#endif
enum { RAIL_START=(ROW_BYTES-RAIL_BYTES)/3 };
_Static_assert((RAIL_START-24)%16==0,"whole NEON chunks between markers");
typedef struct { int ok, left, right, top, mid, end, phase, counter, first_y, first_x, last_y, last_x, bad, outside; unsigned edge; } Marker;

static inline int read_marker(const uint8_t *p,int y){
    unsigned value=0;
    for(int b=0;b<24;b++,p+=3){
        if (p[0]>207 && p[1]>207 && p[2]>207) value|=1u<<b;
        else if(p[0]>24 || p[1]>24 || p[2]>24) return -1;
    }
    return (value&0x1ffffu)==(0x2du|((unsigned)y<<6))?(int)(value>>17):-1;
}
// Locate a marker only for diagnostics. Reject any phase error for live use.
// Do not wrap a line, borrow missing bytes from the next frame or guess phase from content.
static inline int locate_marker(const uint8_t *buf,int y){
    const uint8_t *p=buf+y*ROW_BYTES;
    for(int i=0;i<=384;i++){
        if(read_marker(p+i,y)>=0) return i;
        if(i && y && read_marker(p-i,y)>=0) return -i;
    }
    return -999;
}
static inline Marker markers(const uint8_t *buf){
    Marker s={0};
    s.counter=read_marker(buf,0);
    for(int y=0;y<ROWS;y++){
        const uint8_t *p=buf+y*ROW_BYTES;
        int l=read_marker(p,y),r=read_marker(p+ROW_BYTES-RAIL_BYTES,y);
        s.left+=l<0 || l!=s.counter;
        s.right+=r<0 || r!=s.counter;
    }
    s.top=locate_marker(buf,1);
    s.mid=locate_marker(buf,ROWS/2);
    s.end=locate_marker(buf,ROWS-1);
    // Match sixteen pixels at once in the common case. Fall back to
    // scalar diagnostics if even one element is outside the inner band.
    static const uint8_t top[12]={0,255,0,0,255,0,255,0,255,255,0,255};
    static const uint8_t bottom[6]={255,0,0,0,0,255};
    // The first line also exposed an intermittent phase change within a row.
    // Check interior pixel pairs in both stripes, including the first and last line.
    for(int k=0;k<2;k++) for(int i=0;i<86;i++){
        int y=k ? ROWS-1-i:i;
        const uint8_t *p=buf+y*ROW_BYTES;
        uint8_t expected[48];
        for(int j=0;j<48;j++)expected[j]=k?bottom[j%6]:top[j%12];
        uint8x16_t ref0=vld1q_u8(expected),ref1=vld1q_u8(expected+16),ref2=vld1q_u8(expected+32);
        uint8x16_t wrong=vdupq_n_u8(0);
        for(int x=24;x<RAIL_START;x+=16){
            const uint8_t *a=p+3*x;
            wrong=vmaxq_u8(wrong,veorq_u8(vld1q_u8(a),ref0));
            wrong=vmaxq_u8(wrong,veorq_u8(vld1q_u8(a+16),ref1));
            wrong=vmaxq_u8(wrong,veorq_u8(vld1q_u8(a+32),ref2));
        }
        if(vmaxvq_u8(wrong)<=24)continue;
        for(int x=24;x<RAIL_START;x++){
            const uint8_t *v=p+3*x;
            int a=k?!(x&1):!!(x&2), b=!k&&!a, c=k?!a:a;
            if((a?v[0]<207:v[0]>24)||(b?v[1]<207:v[1]>24)||(c?v[2]<207:v[2]>24)){
                if(ROWS!=1080 || y<1077 || x<874 || x>882)s.outside++;
                else s.edge|=1u<<((y-1077)*9+x-874);
                if(!s.bad){s.first_x=x;s.first_y=y;}
                if(!s.bad || s.last_y!=y)s.phase++;
                s.last_y=y;s.last_x=x;s.bad++;
            }
        }
    }
    s.ok=!s.left && !s.right && !s.phase;
    return s;
}
// A separate diagnostic result. Never classify a partially obscured
// pattern as a clean capture. This exception applies to the lab page only.
static inline int geometry4(Marker m){
    const char *control=getenv("RM10_CONTROL_BITS");
    if(!control || strtoul(control,NULL,10)!=m.edge)return 0;
    return !m.left && !m.right && !m.outside && m.bad==6 && m.phase==3 &&
           m.first_x==878 && m.first_y==1079 && m.last_x==878 && m.last_y==1077;
}
