// SPDX-License-Identifier: GPL-2.0
// No device, desktop, input transmission or network. Render into SDL dummy.
#include "view.c"
#include <assert.h>
static void (*sink)(CVPixelBufferRef,const uint8_t *);
void set_display_sink(void (*cb)(CVPixelBufferRef,const uint8_t *)) { sink=cb; }
int LiSendKeyboardEvent(short k,char d,char m) { (void)k;(void)d;(void)m; abort(); }
int LiSendMouseButtonEvent(char a,int b) { (void)a;(void)b;abort(); }
int LiSendMousePositionEvent(short x,short y,short w,short h) { (void)x;(void)y;(void)w;(void)h;abort(); }
int LiSendScrollEvent(signed char a) { (void)a;abort(); }
static uint8_t pattern[P];
int main(void) {
    setenv("SDL_VIDEODRIVER","dummy",1);
    assert(!viewer_open() && sink);
    CVPixelBufferRef b=NULL;
    assert(!CVPixelBufferCreate(NULL,W,H,kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,NULL,&b));
    assert(!CVPixelBufferLockBaseAddress(b,0));
    for (int i=0;i<2;i++) memset(CVPixelBufferGetBaseAddressOfPlane(b,i),128,
                               CVPixelBufferGetBytesPerRowOfPlane(b,i)*(H>>i));
    CVPixelBufferUnlockBaseAddress(b,0);
    for (int row=0;row<H;row++) memset(pattern+W*row,row%2 ? 96 : 160,W);
    sink(b,NULL);
    assert(ready && !enhanced && pixels[0]>=129 && pixels[0]<=132 && pixels[3]==255);
    assert(viewer_pump()==1);
    sink(b,pattern);
    assert(ready && enhanced && pixels[0]>180 && pixels[W*4]<80 &&
           pixels[4*P-4]<80 && pixels[4*P-1]==255);
    assert(viewer_pump()==1);
    base_only=1;
    sink(b,pattern);
    assert(ready && !enhanced && pixels[0]==pixels[4*P-4]);
    assert(viewer_pump()==1);
    assert(vk(SDL_SCANCODE_A)=='A' && vk(SDL_SCANCODE_0)=='0');
    viewer_release();
    viewer_close();
    CVPixelBufferRelease(b);
    assert(!sink);
    puts("SDL adaptive and base color checks OK");
}
