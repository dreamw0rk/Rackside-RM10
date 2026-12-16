// SPDX-License-Identifier: GPL-3.0-or-later
#import "Chroma444.h"
#define RM10_WIDE444 1
#define RM10_DYNAMIC_444 1
#include "../../research/rm10-612/dual444/wire.h"
#define RM10_METAL_ADAPTER 1
#define RM10_444 1
#include "vt422.h"
_Static_assert(NM4==RN444MaskBytes && NT4==RN444Tiles,"v3 mask size");

@implementation RNChroma444 {
    uint8_t _scratch[DETAIL_LIMIT];
    Decoder *_decoder;
    CVPixelBufferRef _cached;
    uint32_t _generation;
    BOOL _pending, _wide;
}
- (instancetype)initWithWide:(BOOL)wide {
    if ((self=[super init])) _wide=wide;
    return self;
}
- (void)dealloc {
    if (_decoder) { release_decoder(_decoder); free(_decoder); }
    if (_cached) CVPixelBufferRelease(_cached);
}
- (RN444Tag)parse:(const uint8_t *)au length:(size_t)length {
    RN444Tag tag={0};
    if (!au || length<28 || length>8388608) return tag;
    while (length && !au[length-1]) length--;
    if (length<28 || au[length-1]!=128) return tag;
    // One serial Moonlight producer. read4 checks the UUID, size, RBSP,
    // generation and unused bits including the padded tail of the grid.
    size_t i=length-3,bytes=0;
    while (i>=3 && length-i<=SEI_LIMIT && !(au[i-1]==1 && !au[i-2] && !au[i-3])) i--;
    uint8_t mask[GRID_BYTES];
    uint32_t generation=0;
    if (i<3 || length-i>SEI_LIMIT || !read4(au+i,length-i,&generation,_scratch,&bytes,mask)) return tag;
    // The v3 wire mask always has 203 bytes. HD uses only its first 1,020 bits.
    if (!_wide) {
        if (mask[127]&0xf0) return tag;
        for (size_t k=128;k<GRID_BYTES;k++) if (mask[k]) return tag;
    }
    tag.generation=generation;
    memcpy(tag.mask,mask,sizeof(tag.mask));
    for (size_t k=0;k<sizeof(tag.mask);k++) tag.tiles+=__builtin_popcount(tag.mask[k]);
    if (!bytes) return tag;
    @synchronized(self) {
        if (_generation==generation || _pending) return tag;
        _pending=YES;
    }
    NSData *packet=[NSData dataWithBytes:_scratch length:bytes];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        @autoreleasepool {
            if (!self->_decoder) {
                self->_decoder=calloc(1,sizeof(Decoder));
                if (self->_decoder) {
                    self->_decoder->width=self->_wide ? 2304 : 1920;
                    self->_decoder->height=self->_wide ? 1440 : 1080;
                }
            }
            BOOL ok=self->_decoder && !decode(self->_decoder,packet.bytes,(int)packet.length);
            if (!ok && self->_decoder) release_decoder(self->_decoder);
            @synchronized(self) {
                if (ok) {
                    if (self->_cached) CVPixelBufferRelease(self->_cached);
                    self->_cached=CVPixelBufferRetain(self->_decoder->pic);
                    self->_generation=generation;
                }
                self->_pending=NO;
            }
        }
    });
    return tag;
}
- (CVPixelBufferRef)copyDetail:(uint32_t)generation {
    @synchronized(self) {
        return generation && _generation==generation && _cached ? CVPixelBufferRetain(_cached) : NULL;
    }
}
@end
