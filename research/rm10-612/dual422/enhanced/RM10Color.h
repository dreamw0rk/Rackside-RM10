// SPDX-License-Identifier: GPL-3.0-or-later
// Experimental opt-in bridge for the Metal renderer. One instance per VT session.
#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#define RM10_METAL_ADAPTER 1
#include "vt422.h"
#include "extension.h"
#undef RM10_METAL_ADAPTER

static CFStringRef const RM10Plane=CFSTR("org.rackside.rm10.uv422.v1");

@interface RM10Color : NSObject
- (uint32_t)prepare:(const uint8_t *)data length:(int)length;
- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)generation;
@end

@implementation RM10Color {
    Decoder *_decoder;
    CVPixelBufferPoolRef _pool;
    CVPixelBufferRef _last, _detail;
    uint32_t _lastNumber, _cache;
    BOOL _pending;
    uint8_t *_scratch;
}
- (instancetype)init {
    if (!(self=[super init])) return nil;
    NSDictionary *attrs=@{(id)kCVPixelBufferWidthKey:@(W/2),
        (id)kCVPixelBufferHeightKey:@(H),
        (id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_TwoComponent8),
        (id)kCVPixelBufferIOSurfacePropertiesKey:@{},
        (id)kCVPixelBufferMetalCompatibilityKey:@YES};
    if (CVPixelBufferPoolCreate(NULL,NULL,(__bridge CFDictionaryRef)attrs,&_pool)) return nil;
    _scratch=malloc(DETAIL_LIMIT);
    if (!_scratch) return nil;
    return self;
}

- (void)dealloc {
    if (_decoder) { release_decoder(_decoder); free(_decoder); }
    if (_pool) CVPixelBufferPoolRelease(_pool);
    if (_detail) CVPixelBufferRelease(_detail);
    if (_last) CVPixelBufferRelease(_last);
    free(_scratch);
}

// Only a final HEVC user-data SEI with the RM10 identifier can start the worker.
// Submission is serialized by the host. Never queue more than one update.
- (uint32_t)prepare:(const uint8_t *)data length:(int)length {
    if (!data || length<28 || length>8388608) return 0;
    int end=length;
    while (end>0 && !data[end-1]) --end;
    if (end<28 || data[end-1]!=128) return 0;
    for (int i=end-3;i>=3 && end-i<=SEI_LIMIT;--i) {
        if (data[i-1]!=1 || data[i-2] || data[i-3]) continue;
        uint32_t gen=0;
        size_t bytes=0;
        if (!read_detail(data+i,end-i,&gen,_scratch,&bytes)) return 0;
        if (!bytes) return gen;
        @synchronized(self) {
            if (_cache==gen || _pending) return gen;
            _pending=YES;
        }
        NSData *packet=[NSData dataWithBytes:_scratch length:bytes];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            if (!self->_decoder) self->_decoder=calloc(1,sizeof(Decoder));
            BOOL ok=self->_decoder && decode(self->_decoder,packet.bytes,(int)packet.length)==0;
            @synchronized(self) {
                if (ok) {
                    if (self->_detail) CVPixelBufferRelease(self->_detail);
                    self->_detail=CVPixelBufferRetain(self->_decoder->pic);
                    self->_cache=gen;
                }
                self->_pending=NO;
            }
        });
        return gen;
    }
    return 0;
}

- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)generation {
    if (!frame) return NO;
    CVBufferRemoveAttachment(frame,RM10Plane);
    if (CVPixelBufferGetPixelFormatType(frame)!=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        CVPixelBufferGetWidth(frame)!=W || CVPixelBufferGetHeight(frame)!=H ||
        CVPixelBufferGetPlaneCount(frame)!=2 || STRIDE(frame,1)<W) return NO;
    CVPixelBufferRef previous=NULL,side=NULL;
    uint32_t last;
    @synchronized(self) {
        previous=_last;
        last=_lastNumber;
        _last=CVPixelBufferRetain(frame);
        _lastNumber=n;
        if (generation && generation==_cache && _detail) side=CVPixelBufferRetain(_detail);
    }
    BOOL ok=side && (!(generation&0x80000000u) || base_equal(n,last,previous,frame));
    if (previous) CVPixelBufferRelease(previous);
    if (!side) return NO;
    CVPixelBufferRef uv=NULL;
    NSDictionary *limit=@{(id)kCVPixelBufferPoolAllocationThresholdKey:@8};
    if (ok && !CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL,_pool,
             (__bridge CFDictionaryRef)limit,&uv)) {
        ok=NO;
        if (CVPixelBufferGetBytesPerRow(uv)==W && !CVPixelBufferLockBaseAddress(uv,0)) {
            if (!CVPixelBufferLockBaseAddress(frame,kCVPixelBufferLock_ReadOnly)) {
                if (!CVPixelBufferLockBaseAddress(side,kCVPixelBufferLock_ReadOnly)) {
                    join_uv(ADDR(frame,1),STRIDE(frame,1),ADDR(side,0),STRIDE(side,0),
                            ADDR(side,1),STRIDE(side,1),CVPixelBufferGetBaseAddress(uv));
                    CVPixelBufferUnlockBaseAddress(side,kCVPixelBufferLock_ReadOnly);
                    ok=YES;
                }
                CVPixelBufferUnlockBaseAddress(frame,kCVPixelBufferLock_ReadOnly);
            }
            CVPixelBufferUnlockBaseAddress(uv,0);
        }
        if (ok) CVBufferSetAttachment(frame,RM10Plane,uv,kCVAttachmentMode_ShouldNotPropagate);
        CVPixelBufferRelease(uv);
    } else ok=NO;
    CVPixelBufferRelease(side);
    return ok;
}
@end

// The existing shader scales coordinates using the actual texture sizes.
// Retain both the IOSurface and texture wrapper until the GPU has finished.
static inline id<MTLTexture> RM10Texture(CVPixelBufferRef frame, CVMetalTextureCacheRef cache,
                                       id<MTLCommandBuffer> buffer) {
    CVPixelBufferRef plane=(CVPixelBufferRef)CVBufferCopyAttachment(frame,RM10Plane,NULL);
    if (!plane) return nil;
    CVMetalTextureRef wrapper=NULL;
    CVReturn rc=CVMetalTextureCacheCreateTextureFromImage(NULL,cache,plane,NULL,
                                MTLPixelFormatRG8Unorm,W/2,H,0,&wrapper);
    id<MTLTexture> result=!rc && wrapper ? CVMetalTextureGetTexture(wrapper) : nil;
    if (result) {
        [buffer addCompletedHandler:^(id<MTLCommandBuffer> _) {
            CFRelease(wrapper);
            CVPixelBufferRelease(plane);
        }];
    } else {
        if (wrapper) CFRelease(wrapper);
        CVPixelBufferRelease(plane);
    }
    return result;
}
#undef ADDR
#undef STRIDE
