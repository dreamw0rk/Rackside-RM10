// SPDX-License-Identifier: GPL-2.0
// macOS lab client for synthetic Annex B pairs. Require hardware on both tracks.
#include "residual.h"
#include <CoreMedia/CoreMedia.h>
#include <VideoToolbox/VideoToolbox.h>
#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef struct {
    VTDecompressionSessionRef session;
    CMVideoFormatDescriptionRef format;
    CVPixelBufferRef pic;
    uint8_t scratch[2*P+64];
} Decoder;
static Decoder primary, detail;
static uint8_t uv422[P];

static uint64_t now(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000; }
static void output(void *ref, void *ctx, OSStatus s, VTDecodeInfoFlags flags,
                   CVImageBufferRef image, CMTime t, CMTime duration) {
    (void)ctx; (void)flags; (void)t; (void)duration;
    Decoder *d=ref;
    if (!s && image && !d->pic) d->pic=CVPixelBufferRetain(image);
}
static void release_image(Decoder *d) {
    if (d->pic) CVPixelBufferRelease(d->pic);
    d->pic=NULL;
}
void reset(void) {
    Decoder *decoders[]={&primary,&detail};
    for (int i=0;i<2;i++) {
        Decoder *d=decoders[i];
        if (d->session) {
            VTDecompressionSessionInvalidate(d->session);
            CFRelease(d->session);
            d->session=NULL;
        }
        if (d->format) CFRelease(d->format);
        d->format=NULL;
        release_image(d);
    }
}
static int setup(Decoder *d,const uint8_t **ps,size_t *sizes) {
    if (!ps[0] || !ps[1] || !ps[2] ||
        CMVideoFormatDescriptionCreateFromHEVCParameterSets(NULL,3,ps,sizes,4,NULL,&d->format)) return 1;
    CMVideoDimensions dims=CMVideoFormatDescriptionGetDimensions(d->format);
    if (dims.width!=W || dims.height!=(d==&primary ? H : AH)) return 2;
    VTDecompressionOutputCallbackRecord callback={output,d};
    CFMutableDictionaryRef opts=CFDictionaryCreateMutable(NULL,1,&kCFTypeDictionaryKeyCallBacks,
                                                          &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(opts,kVTVideoDecoderSpecification_RequireHardwareAcceleratedVideoDecoder,
                         kCFBooleanTrue);
    OSStatus err=VTDecompressionSessionCreate(NULL,d->format,opts,NULL,&callback,&d->session);
    CFRelease(opts);
    if (err) return 3;
    CFTypeRef hw=NULL;
    err=VTSessionCopyProperty(d->session,kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder,
                              NULL,&hw);
    int confirmed=!err && hw && CFEqual(hw,kCFBooleanTrue);
    if (hw) CFRelease(hw);
    if (!confirmed) return 4;
    VTSessionSetProperty(d->session,kVTDecompressionPropertyKey_RealTime,kCFBooleanTrue);
    return 0;
}
static int prefix(const uint8_t *p,int n,int i) {
    for (;i+3<n;i++)
        if (!p[i] && !p[i+1] && (p[i+2]==1 || (!p[i+2] && p[i+3]==1))) return i;
    return n;
}
static int decode(Decoder *d,const uint8_t *au,int n) {
    if (n<6 || n>2*P) return 5;
    release_image(d);
    const uint8_t *ps[3]={NULL};
    size_t lens[3]={0}, len=0;
    for (int i=prefix(au,n,0);i<n;) {
        int start=i+(au[i+2]==1 ? 3 : 4);
        if (start+2>n) return 6;
        int next=prefix(au,n,start+2);
        int type=(au[start]>>1)&63, bytes=next-start;
        if (type>=32 && type<=34) {
            ps[type-32]=au+start;
            lens[type-32]=bytes;
        } else {
            if (len+bytes+4>sizeof(d->scratch)) return 7;
            uint32_t size=htonl(bytes);
            memcpy(d->scratch+len,&size,4);
            memcpy(d->scratch+len+4,au+start,bytes);
            len+=bytes+4;
        }
        i=next;
    }
    if (!len) return 8;
    if (!d->session) {
        int rc=setup(d,ps,lens);
        if (rc) return rc;
    }
    CMBlockBufferRef block=NULL;
    CMSampleBufferRef sample=NULL;
    OSStatus err=CMBlockBufferCreateWithMemoryBlock(NULL,d->scratch,len,kCFAllocatorNull,NULL,
                                                    0,len,0,&block);
    if (!err) err=CMSampleBufferCreateReady(NULL,block,d->format,1,0,NULL,1,&len,&sample);
    if (!err) err=VTDecompressionSessionDecodeFrame(d->session,sample,0,NULL,NULL);
    if (!err && !d->pic) err=VTDecompressionSessionWaitForAsynchronousFrames(d->session);
    if (sample) CFRelease(sample);
    if (block) CFRelease(block);
    if (err || !d->pic) return 9;
    CVPixelBufferRef pic=d->pic;
    if (CVPixelBufferGetWidth(pic)!=W || CVPixelBufferGetHeight(pic)!=(d==&primary ? H : AH) ||
        CVPixelBufferGetPixelFormatType(pic)!=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        CVPixelBufferGetPlaneCount(pic)!=2 || CVPixelBufferGetBytesPerRowOfPlane(pic,0)<W ||
        CVPixelBufferGetBytesPerRowOfPlane(pic,1)<W) return 10;
    return 0;
}
#define ADDR(a,b) ((uint8_t *)CVPixelBufferGetBaseAddressOfPlane((a),(b)))
#define STRIDE(a,b) CVPixelBufferGetBytesPerRowOfPlane((a),(b))
int receive(const uint8_t *main_au,int m,const uint8_t *extra,int e,uint64_t *times) {
    times[0]=now();
    int err=decode(&primary,main_au,m);
    if (err) return err;
    times[1]=now();
    if (e) {
        err=decode(&detail,extra,e);
        if (err) return 20+err;
    }
    times[2]=now();
    if (e) {
        CVPixelBufferRef p=primary.pic,d=detail.pic;
        if (CVPixelBufferLockBaseAddress(p,kCVPixelBufferLock_ReadOnly)) return 41;
        if (CVPixelBufferLockBaseAddress(d,kCVPixelBufferLock_ReadOnly)) {
            CVPixelBufferUnlockBaseAddress(p,kCVPixelBufferLock_ReadOnly);
            return 42;
        }
        join_uv(ADDR(p,1),STRIDE(p,1),ADDR(d,0),STRIDE(d,0),ADDR(d,1),STRIDE(d,1),uv422);
        CVPixelBufferUnlockBaseAddress(d,kCVPixelBufferLock_ReadOnly);
        CVPixelBufferUnlockBaseAddress(p,kCVPixelBufferLock_ReadOnly);
    }
    times[3]=now();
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
