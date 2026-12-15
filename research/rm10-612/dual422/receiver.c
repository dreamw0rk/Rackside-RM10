// SPDX-License-Identifier: GPL-2.0
#include "vt422.h"
void reset(void) {release_decoders();}
int receive(const uint8_t *main_au,int m,const uint8_t *extra,int e,uint64_t *times) {
    times[0]=decoder_us();
    int err=decode(&primary,main_au,m);
    if (err) return err;
    times[1]=decoder_us();
    if (e) {
        err=decode(&detail,extra,e);
        if (err) return 20+err;
    }
    times[2]=decoder_us();
    if (e && (err=compose422(primary.pic,detail.pic))) return err;
    times[3]=decoder_us();
    return 0;
}

// Called outside the measured interval, for the synthetic panel only.
int crop(int x,int dual,uint8_t *dest,size_t len) {
    const int width=296;
    CVPixelBufferRef p=primary.pic;
    if (!p || x<0 || x+width>W || x%2 || len!=2*PANEL_H*width ||
        CVPixelBufferLockBaseAddress(p,kCVPixelBufferLock_ReadOnly)) return 1;
    for (int j=0;j<PANEL_H;j++) {
        int y=378+j;
        memcpy(dest+j*width,ADDR(p,0)+y*STRIDE(p,0)+x,width);
        const uint8_t *uv=dual ? uv422+y*W : ADDR(p,1)+(y/2)*STRIDE(p,1);
        memcpy(dest+(j+PANEL_H)*width,uv+x,width);
    }
    CVPixelBufferUnlockBaseAddress(p,kCVPixelBufferLock_ReadOnly);
    return 0;
}
