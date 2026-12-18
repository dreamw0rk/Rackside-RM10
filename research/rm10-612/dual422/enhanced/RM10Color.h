// SPDX-License-Identifier: GPL-3.0-or-later
// Experimental opt-in bridge for the Metal renderer. One instance per VT session.
#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#define RM10_METAL_ADAPTER 1
#define RM10_DYNAMIC_422 1
#include "vt422.h"
#undef RM10_DYNAMIC_422
#include "extension.h"
#undef RM10_METAL_ADAPTER

static CFStringRef const RM10Plane=CFSTR("org.rackside.rm10.uv422.v1");

// Delayed metadata can only improve blocks for which both decoded planes
// match the immediate predecessor exactly. Do not compare padding bytes.
enum { TileX=64, TileY=32, Columns=W/TileX, Rows=H/TileY, Tiles=Columns*Rows };
_Static_assert(W%TileX==0 && H%TileY==0, "chroma tile geometry");
static unsigned RM10Match(CVPixelBufferRef prior, CVPixelBufferRef frame, uint8_t *dirty) {
    if (!prior || STRIDE(prior,0)<W || STRIDE(prior,1)<W || STRIDE(frame,0)<W ||
        CVPixelBufferLockBaseAddress(prior,kCVPixelBufferLock_ReadOnly)) return 0;
    unsigned good=Tiles;
    for (int p=0;p<2;p++) {
        const size_t a=STRIDE(prior,p), b=STRIDE(frame,p);
        for (int y=0;y<(H>>p);y++) {
            const uint8_t *left=ADDR(prior,p)+a*y, *right=ADDR(frame,p)+b*y;
            if (!memcmp(left,right,W)) continue;
            uint8_t *row=dirty+((y<<p)/TileY)*Columns;
            for (int x=0;x<Columns;x++) {
                if (!row[x] && memcmp(left+x*TileX,right+x*TileX,TileX)) {
                    row[x]=1;
                    --good;
                }
            }
        }
    }
    CVPixelBufferUnlockBaseAddress(prior,kCVPixelBufferLock_ReadOnly);
    return good;
}
// The upstream compute kernel uses integer nearest-neighbour chroma reads.
// Replicating each current base row twice gives that same result in 4:2:2.
static void RM10Restore(CVPixelBufferRef frame, const uint8_t *dirty, uint8_t *out) {
    const size_t stride=STRIDE(frame,1);
    for (int i=0;i<Tiles;i++) if (dirty[i]) {
        const int x=(i%Columns)*TileX, top=i/Columns*TileY;
        for (int y=top;y<top+TileY;y+=2) {
            const uint8_t *base=ADDR(frame,1)+(y/2)*stride+x;
            memcpy(out+y*W+x,base,TileX);
            memcpy(out+(y+1)*W+x,base,TileX);
        }
    }
}

enum { RM10MaxTiles=54*45, RM10MaxMask=(RM10MaxTiles+7)/8 };
@interface RM10Color : NSObject
- (instancetype)initWithWidth:(int)width height:(int)height;
- (uint32_t)prepare:(const uint8_t *)data length:(int)length;
- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)generation;
- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)generation matched:(unsigned *)count;
// Resolve generation and frame continuity once for either compositor.
// The caller owns the returned detail and previous buffers on success.
- (CVPixelBufferRef)copySelectedDetail:(CVPixelBufferRef)frame number:(uint32_t)n
                       generation:(uint32_t)generation previous:(CVPixelBufferRef *)prior
                       mask:(uint8_t *)mask CF_RETURNS_RETAINED;
@end

@implementation RM10Color {
    Decoder *_decoder;
    CVPixelBufferPoolRef _pool;
    CVPixelBufferRef _last, _detail;
    uint32_t _lastNumber, _cache, _serial;
    struct { uint32_t token,gen; uint8_t mask[RM10MaxMask]; } _masks[64];
    int _width,_height;
    unsigned _tiles,_version;
    BOOL _pending;
    uint8_t *_scratch;
}
- (instancetype)init { return [self initWithWidth:W height:H]; }
- (instancetype)initWithWidth:(int)width height:(int)height {
    if (!(self=[super init])) return nil;
    _version=grid_version(width,height);
    if (!_version) return nil;
    _width=width; _height=height;
    _tiles=((width+63)/64)*((height+31)/32);
    if (_tiles>RM10MaxTiles) return nil;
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
        uint8_t mask[RM10MaxMask]={0};
        int partial=0;
        if (!read_grid_geometry(data+i,end-i,&gen,_scratch,&bytes,mask,&partial,_version,_tiles) ||
            (gen&0x40000000u)) return 0;
        uint32_t ticket=gen;
        @synchronized(self) {
            if (partial) {
                ticket=(++_serial&0x3fffffffu)|0x40000000u;
                unsigned slot=ticket%64;
                _masks[slot].token=ticket;
                _masks[slot].gen=gen;
                memcpy(_masks[slot].mask,mask,(_tiles+7)/8);
            }
            if (!bytes || _cache==gen || _pending) return ticket;
            _pending=YES;
        }
        NSData *packet=[NSData dataWithBytes:_scratch length:bytes];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
            if (!self->_decoder) self->_decoder=calloc(1,sizeof(Decoder));
            if (self->_decoder) {
                self->_decoder->width=self->_width;
                self->_decoder->height=self->_height/3;
            }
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
        return ticket;
    }
    return 0;
}

// Resolve generation and frame continuity once for either compositor.
// The caller owns the returned detail and previous buffers on success.
- (CVPixelBufferRef)copySelectedDetail:(CVPixelBufferRef)frame number:(uint32_t)n
                       generation:(uint32_t)generation previous:(CVPixelBufferRef *)prior
                       mask:(uint8_t *)mask CF_RETURNS_RETAINED {
    *prior=NULL;
    CVPixelBufferRef previous=NULL,side=NULL;
    uint32_t last;
    memset(mask,0xff,(_tiles+7)/8);
    BOOL partial=(generation&0x40000000u)!=0;
    @synchronized(self) {
        previous=_last;
        last=_lastNumber;
        _last=CVPixelBufferRetain(frame);
        _lastNumber=n;
        if (partial) {
            unsigned slot=generation%64;
            if (_masks[slot].token==generation) {
                generation=_masks[slot].gen;
                memcpy(mask,_masks[slot].mask,(_tiles+7)/8);
            } else generation=0;
        }
        if (generation && generation==_cache && _detail) side=CVPixelBufferRetain(_detail);
    }
    BOOL delayed=(generation&0x80000000u)!=0;
    BOOL ok=side && CVPixelBufferGetWidth(frame)==(size_t)_width &&
        CVPixelBufferGetHeight(frame)==(size_t)_height &&
        (!delayed || (previous && n==last+1u && CVPixelBufferGetWidth(previous)==(size_t)_width &&
                      CVPixelBufferGetHeight(previous)==(size_t)_height));
    if (!ok) {
        if (previous) CVPixelBufferRelease(previous);
        if (side) CVPixelBufferRelease(side);
        return NULL;
    }
    if (delayed) *prior=previous;
    else if (previous) CVPixelBufferRelease(previous);
    return side;
}

- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)generation {
    return [self attach:frame number:n generation:generation matched:NULL];
}
- (BOOL)attach:(CVPixelBufferRef)frame number:(uint32_t)n generation:(uint32_t)generation matched:(unsigned *)count {
    if (count) *count=0;
    if (_width!=W || _height!=H) return NO;
    if (!frame) return NO;
    CVBufferRemoveAttachment(frame,RM10Plane);
    if (CVPixelBufferGetPixelFormatType(frame)!=kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
        CVPixelBufferGetWidth(frame)!=W || CVPixelBufferGetHeight(frame)!=H ||
        CVPixelBufferGetPlaneCount(frame)!=2 || STRIDE(frame,1)<W) return NO;
    CVPixelBufferRef previous=NULL;
    uint8_t mask[GRID_BYTES];
    CVPixelBufferRef side=[self copySelectedDetail:frame number:n generation:generation
                                      previous:&previous mask:mask];
    if (!side) return NO;
    BOOL ok=YES,delayed=previous!=NULL,partial=(generation&0x40000000u)!=0;
    CVPixelBufferRef uv=NULL;
    NSDictionary *limit=@{(id)kCVPixelBufferPoolAllocationThresholdKey:@8};
    if (ok && !CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(NULL,_pool,
             (__bridge CFDictionaryRef)limit,&uv)) {
        ok=NO;
        if (CVPixelBufferGetBytesPerRow(uv)==W && !CVPixelBufferLockBaseAddress(uv,0)) {
            if (!CVPixelBufferLockBaseAddress(frame,kCVPixelBufferLock_ReadOnly)) {
                uint8_t dirty[Tiles]={0};
                unsigned good=delayed ? RM10Match(previous,frame,dirty) : Tiles;
                if (partial && good) {
                    for (unsigned i=0;i<Tiles;i++) if (!dirty[i] && !grid_has(mask,i)) {
                        dirty[i]=1;
                        good--;
                    }
                }
                // Preserve the whole-frame contract for the original overlay.
                if (good && (good==Tiles || count) &&
                    !CVPixelBufferLockBaseAddress(side,kCVPixelBufferLock_ReadOnly)) {
                    join_uv(ADDR(frame,1),STRIDE(frame,1),ADDR(side,0),STRIDE(side,0),
                            ADDR(side,1),STRIDE(side,1),CVPixelBufferGetBaseAddress(uv));
                    if (good<Tiles) RM10Restore(frame,dirty,CVPixelBufferGetBaseAddress(uv));
                    if (count) *count=good;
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
    if (previous) CVPixelBufferRelease(previous);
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
