// SPDX-License-Identifier: GPL-3.0-or-later
// 1080p Adaptive 4:4:4. One decoder and one generation cache per video session.
#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "wire.h"
#define RM10_METAL_ADAPTER 1
#define RM10_444 1
#include "vt422.h"
#undef RM10_444
#undef RM10_METAL_ADAPTER
static CFStringRef const RM10Plane=CFSTR("org.rackside.rm10.uv444.v3");

@interface RM10Color : NSObject
- (uint32_t)prepare:(const uint8_t *)data length:(int)length;
- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)token matched:(unsigned *)count;
@end
@implementation RM10Color {
    Decoder *_decoder;
    CVPixelBufferPoolRef _pool;
    CVPixelBufferRef _detail;
    uint32_t _serial,_cache;
    BOOL _pending;
    uint8_t *_scratch;
    struct { uint32_t token,gen; uint8_t mask[GRID_BYTES]; } _slots[64];
}
- (instancetype)init {
    if (!(self=[super init])) return nil;
    NSDictionary *attrs=@{(id)kCVPixelBufferWidthKey:@(FW4),
        (id)kCVPixelBufferHeightKey:@(FH4),
        (id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_TwoComponent8),
        (id)kCVPixelBufferIOSurfacePropertiesKey:@{},
        (id)kCVPixelBufferMetalCompatibilityKey:@YES};
    if(CVPixelBufferPoolCreate(NULL,NULL,(__bridge CFDictionaryRef)attrs,&_pool)) return nil;
    _scratch=malloc(DETAIL_LIMIT);
    return _scratch?self:nil;
}
- (void)dealloc {
    if(_decoder){release_decoder(_decoder);free(_decoder);}
    if(_pool) CVPixelBufferPoolRelease(_pool);
    if(_detail) CVPixelBufferRelease(_detail);
    free(_scratch);
}
// Never hold up the main VideoToolbox queue waiting for detail. Every AU
// carries a new, frame-scoped mask. Older tokens may be evicted, never reused.
- (uint32_t)prepare:(const uint8_t *)data length:(int)length {
    if(!data || length<28 || length>8388608) return 0;
    int end=length;
    while(end && !data[end-1])--end;
    if(end<28 || data[end-1]!=128)return 0;
    for(int i=end-3;i>=3 && end-i<=SEI_LIMIT;--i){
        if(data[i-1]!=1 || data[i-2] || data[i-3])continue;
        uint32_t gen=0,token;
        size_t bytes=0;
        uint8_t mask[GRID_BYTES];
        NSData *packet;
        @synchronized(self){
            if(!read4(data+i,end-i,&gen,_scratch,&bytes,mask)) return 0;
            token=++_serial;
            if(!token) token=++_serial;
            unsigned slot=token%64;
            _slots[slot].token=token;
            _slots[slot].gen=gen;
            memcpy(_slots[slot].mask,mask,GRID_BYTES);
            if(!bytes || _cache==gen || _pending)return token;
            packet=[NSData dataWithBytes:_scratch length:bytes];
            _pending=YES;
        }
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            if(!self->_decoder)self->_decoder=calloc(1,sizeof(Decoder));
            BOOL ok=self->_decoder && decode(self->_decoder,packet.bytes,(int)packet.length)==0;
            if(!ok && self->_decoder)release_decoder(self->_decoder);
            @synchronized(self){
                if(ok){
                    if(self->_detail)CVPixelBufferRelease(self->_detail);
                    self->_detail=CVPixelBufferRetain(self->_decoder->pic);
                    self->_cache=gen;
                }
                self->_pending=NO;
            }
        });
        return token;
    }
    return 0;
}
- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)token matched:(unsigned *)count {
    (void)n;
    if(count)*count=0;
    if(!frame)return NO;
    CVBufferRemoveAttachment(frame,RM10Plane);
    if(!token || CVPixelBufferGetWidth(frame)!=FW4 || CVPixelBufferGetHeight(frame)!=FH4 ||
       CVPixelBufferGetPixelFormatType(frame)!=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
       CVPixelBufferGetPlaneCount(frame)!=2 || STRIDE(frame,1)<FW4)return NO;
    uint8_t mask[GRID_BYTES];
    CVPixelBufferRef side=NULL,uv=NULL;
    @synchronized(self){
        unsigned slot=token%64;
        if(! _detail || _slots[slot].token!=token || _slots[slot].gen!=_cache)return NO;
        side=CVPixelBufferRetain(_detail);
        memcpy(mask,_slots[slot].mask,GRID_BYTES);
    }
    unsigned applied=0;
    NSDictionary *limit=@{(id)kCVPixelBufferPoolAllocationThresholdKey:@8};
    if(!CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL,_pool,(__bridge CFDictionaryRef)limit,&uv)){
        if(CVPixelBufferGetBytesPerRow(uv)>=2*FW4 && !CVPixelBufferLockBaseAddress(uv,0)){
            if(!CVPixelBufferLockBaseAddress(frame,kCVPixelBufferLock_ReadOnly)){
                if(!CVPixelBufferLockBaseAddress(side,kCVPixelBufferLock_ReadOnly)){
                    applied=join4(ADDR(frame,1),STRIDE(frame,1),ADDR(side,0),STRIDE(side,0),
                              ADDR(side,1),STRIDE(side,1),CVPixelBufferGetBaseAddress(uv),CVPixelBufferGetBytesPerRow(uv),mask);
                    CVPixelBufferUnlockBaseAddress(side,kCVPixelBufferLock_ReadOnly);
                }
                CVPixelBufferUnlockBaseAddress(frame,kCVPixelBufferLock_ReadOnly);
            }
            CVPixelBufferUnlockBaseAddress(uv,0);
        }
        if(applied)CVBufferSetAttachment(frame,RM10Plane,uv,kCVAttachmentMode_ShouldNotPropagate);
        CVPixelBufferRelease(uv);
    }
    CVPixelBufferRelease(side);
    if(count)*count=applied;
    return applied!=0;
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
                                MTLPixelFormatRG8Unorm,FW4,FH4,0,&wrapper);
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
