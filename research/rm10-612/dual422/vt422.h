// SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-or-later
// macOS lab client for synthetic Annex B pairs. Require hardware on both tracks.
#pragma once
#ifdef RM10_444
enum { W=FW4, H=FH4, P=FP4, AH=FH4 };
#else
#include "residual.h"
#endif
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
#if defined(RM10_DYNAMIC_444) || defined(RM10_DYNAMIC_422)
    int width, height;
#endif
    uint8_t scratch[2*P+64];
} Decoder;
#if defined(RM10_DYNAMIC_444) || defined(RM10_DYNAMIC_422)
static inline int expected_width(Decoder *d) { return d->width; }
#else
static inline int expected_width(Decoder *d) { (void)d;return W; }
#endif
#if defined(RM10_DYNAMIC_444) || defined(RM10_DYNAMIC_422)
static inline int expected_height(Decoder *d) { return d->height; }
#elif defined(RM10_METAL_ADAPTER)
static inline int expected_height(Decoder *d) { (void)d;return AH; }
#else
static Decoder primary;
static inline int expected_height(Decoder *d) { return d==&primary ? H : AH; }
static Decoder detail;
static uint8_t uv422[P];

static uint64_t decoder_us(void) { return clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000; }
#endif
static void vt_output(void *ref, void *ctx, OSStatus s, VTDecodeInfoFlags flags,
                   CVImageBufferRef image, CMTime t, CMTime duration) {
    (void)ctx; (void)flags; (void)t; (void)duration;
    Decoder *d=ref;
    if (!s && image && !d->pic) d->pic=CVPixelBufferRetain(image);
}
static void release_image(Decoder *d) {
    if (d->pic) CVPixelBufferRelease(d->pic);
    d->pic=NULL;
}
static void release_decoder(Decoder *d) {
    if (d->session) {
        VTDecompressionSessionInvalidate(d->session);
        CFRelease(d->session);
        d->session=NULL;
    }
    if (d->format) CFRelease(d->format);
    d->format=NULL;
    release_image(d);
}
#ifndef RM10_METAL_ADAPTER
static void release_decoders(void) {
    release_decoder(&primary);
    release_decoder(&detail);
}
#endif
static int vt_setup(Decoder *d,const uint8_t **ps,size_t *sizes) {
    if (!ps[0] || !ps[1] || !ps[2] ||
        CMVideoFormatDescriptionCreateFromHEVCParameterSets(NULL,3,ps,sizes,4,NULL,&d->format)) return 1;
    CMVideoDimensions dims=CMVideoFormatDescriptionGetDimensions(d->format);
    if (dims.width!=expected_width(d) || dims.height!=expected_height(d)) return 2;
    VTDecompressionOutputCallbackRecord callback={vt_output,d};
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
        int rc=vt_setup(d,ps,lens);
        if (rc) { release_decoder(d); return rc; }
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
    if (CVPixelBufferGetWidth(pic)!=(size_t)expected_width(d) || CVPixelBufferGetHeight(pic)!=(size_t)expected_height(d) ||
        CVPixelBufferGetPixelFormatType(pic)!=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        CVPixelBufferGetPlaneCount(pic)!=2 || CVPixelBufferGetBytesPerRowOfPlane(pic,0)<(size_t)expected_width(d) ||
        CVPixelBufferGetBytesPerRowOfPlane(pic,1)<(size_t)expected_width(d)) return 10;
    return 0;
}
#define ADDR(a,b) ((uint8_t *)CVPixelBufferGetBaseAddressOfPlane((a),(b)))
#define STRIDE(a,b) CVPixelBufferGetBytesPerRowOfPlane((a),(b))

static inline int base_equal(uint32_t n, uint32_t previous_number, CVPixelBufferRef a, CVPixelBufferRef b) {
    if(!a || !b || previous_number+1u!=n || CVPixelBufferGetWidth(a)!=W ||
       CVPixelBufferGetWidth(b)!=W || CVPixelBufferGetHeight(a)!=H ||
       CVPixelBufferGetHeight(b)!=H || CVPixelBufferGetPixelFormatType(a)!=
       kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
       CVPixelBufferGetPixelFormatType(a)!=CVPixelBufferGetPixelFormatType(b)) return 0;
    if(CVPixelBufferLockBaseAddress(a,kCVPixelBufferLock_ReadOnly)) return 0;
    if(CVPixelBufferLockBaseAddress(b,kCVPixelBufferLock_ReadOnly)) {
        CVPixelBufferUnlockBaseAddress(a,kCVPixelBufferLock_ReadOnly);
        return 0;
    }
    int same=1;
    for(int i=0;i<2 && same;i++) {
        size_t as=STRIDE(a,i),bs=STRIDE(b,i);
        if(as<W || bs<W) {same=0;break;}
        for(int y=0;y<(H>>i);y++) {
            if(memcmp(ADDR(a,i)+as*y,ADDR(b,i)+bs*y,W)) {same=0;break;}
        }
    }
    CVPixelBufferUnlockBaseAddress(b,kCVPixelBufferLock_ReadOnly);
    CVPixelBufferUnlockBaseAddress(a,kCVPixelBufferLock_ReadOnly);
    return same;
}
#ifndef RM10_METAL_ADAPTER
static int compose422(CVPixelBufferRef p,CVPixelBufferRef d) {
    if (!p || !d || CVPixelBufferGetWidth(p)!=W || CVPixelBufferGetHeight(p)!=H ||
        CVPixelBufferGetPixelFormatType(p)!=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        STRIDE(p,1)<W) return 40;
    if (CVPixelBufferLockBaseAddress(p,kCVPixelBufferLock_ReadOnly)) return 41;
    if (CVPixelBufferLockBaseAddress(d,kCVPixelBufferLock_ReadOnly)) {
        CVPixelBufferUnlockBaseAddress(p,kCVPixelBufferLock_ReadOnly);
        return 42;
    }
    join_uv(ADDR(p,1),STRIDE(p,1),ADDR(d,0),STRIDE(d,0),ADDR(d,1),STRIDE(d,1),uv422);
    CVPixelBufferUnlockBaseAddress(d,kCVPixelBufferLock_ReadOnly);
    CVPixelBufferUnlockBaseAddress(p,kCVPixelBufferLock_ReadOnly);
    return 0;
}
#endif
