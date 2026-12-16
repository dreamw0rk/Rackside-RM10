// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include "markers.h"
static uint8_t raw[ROWS*ROW_BYTES+384];
int main(void){
    for(int y=0;y<ROWS;y++){
        uint8_t *p=raw+ROW_BYTES*y;
        for(int x=0;x<ROW_BYTES/3;x++){
            uint8_t *q=p+x*3;
            if(x<24 || x>=ROW_BYTES/3-24) {
                unsigned v=0x2d|y<<6|101<<17;
                memset(q,(v>>(x%24))&1?236:0,3);
            }else if(y<86){
                q[0]=q[2]=(x&2)?236:0;
                q[1]=236-q[0];
            }else if(y>=ROWS-86){
                q[0]=x%2?0:236;
                q[2]=236-q[0];
            }
        }
    }
    assert(markers(raw).ok && markers(raw).counter==101);
    for(int i=0;i<3;i++)for(int j=0;j<=i;j++)raw[(ROWS-3+i)*ROW_BYTES+3*(878+j)]^=255;
    unsetenv("RM10_CONTROL_BITS");
    assert(!markers(raw).ok && !geometry4(markers(raw)));
    char mask[32];
    snprintf(mask,sizeof(mask),"%u",markers(raw).edge);
    setenv("RM10_CONTROL_BITS",mask,1);
    assert(geometry4(markers(raw))==(ROWS==1080));
    for(int i=0;i<3;i++)for(int j=0;j<=i;j++)raw[(ROWS-3+i)*ROW_BYTES+3*(878+j)]^=255;
    raw[4000]^=255;
    assert(!markers(raw).ok);
    raw[4000]^=255;
    raw[ROW_BYTES-RAIL_BYTES+51]^=255;
    assert(!markers(raw).ok);
    raw[ROW_BYTES-RAIL_BYTES+51]^=255;
    const int last=ROWS*ROW_BYTES-RAIL_BYTES-3;
    raw[last]^=255;
    assert(!markers(raw).ok && markers(raw).first_x==ROW_BYTES/3-25);
    raw[last]^=255;
    memmove(raw+152,raw,ROWS*ROW_BYTES);
    Marker m=markers(raw);
    assert(!m.ok && m.mid==152 && m.end==152);
    puts("line marker, counter, first line, right boundary, +152 OK");
}
