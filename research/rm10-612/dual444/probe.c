// SPDX-License-Identifier: GPL-2.0
#include "markers.h"
static int obscured,passes,failures,changes,prev=-1;
static void inspect(const uint8_t *f,int i){
    Marker m=markers(f);
    if(i>=8){
        passes+=m.ok;
        obscured+=geometry4(m);
        failures+=!m.ok;
        changes+=!m.left && !m.right && prev>=0 && prev!=m.counter;
        prev=(!m.left && !m.right)?m.counter:-1;
    }
    if(i==0 || i==8 || i%60==7 || (!m.ok && failures==1))
        fprintf(stderr,"sync index=%d left_bad=%d right_bad=%d offsets=%d,%d,%d stripe_bad=%d first=%d,%d last=%d,%d bad=%d ok=%d\n",
                i,m.left,m.right,m.top,m.mid,m.end,m.phase,m.first_x,m.first_y,m.last_x,m.last_y,m.bad,m.ok);
}
#define RM10_MARKERS
#include "../rgb888/grab.c"
