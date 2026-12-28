// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Keep the mask until both callbacks release it. Completion can race the
// presentation callback, so cycling by frame number would be unsafe.
@interface TileMask : NSObject {
@public
    id<MTLBuffer> buffer;
    NSMutableArray<id<MTLBuffer>> *pool;
    BOOL reused;
}
- (instancetype)initWithDevice:(id<MTLDevice>)device pool:(NSMutableArray *)available;
@end
@implementation TileMask
- (instancetype)initWithDevice:(id<MTLDevice>)device pool:(NSMutableArray *)available {
    if (!(self=[super init])) return nil;
    pool=available;
    if (pool) @synchronized(pool) {
        buffer=pool.lastObject;
        if (buffer) { [pool removeLastObject]; reused=YES; }
    }
    if (!buffer) buffer=[device newBufferWithLength:((RM10MaxTiles+3)&~3u) options:MTLResourceStorageModeShared];
    return buffer?self:nil;
}
- (void)dealloc {
    if (pool && buffer) @synchronized(pool) {
        if (pool.count<3) [pool addObject:buffer];
    }
}
@end

// A frame owns its video surfaces and any Metal wrappers until the command
// completes. Do not attach the previous image to the current CVPixelBuffer:
// this would retain an unbounded chain of decoder output buffers.
@interface MetalFrame : NSObject {
@public
    CVPixelBufferRef image, previous, detail;
    CVMetalTextureRef wrappers[6];
    uint8_t mask[RM10MaxMask];
    uint32_t number, generation;
    uint64_t arrival;
#if !TARGET_OS_IOS
    uint64_t flowID;
#endif
    unsigned matched;
    BOOL chroma444;
    id<MTLBuffer> valid;
    TileMask *maskLease;
}
- (id<MTLTexture>)plane:(int)index;
@end
@implementation MetalFrame
- (id<MTLTexture>)plane:(int)index {
    return wrappers[index] ? CVMetalTextureGetTexture(wrappers[index]) : nil;
}
- (void)dealloc {
    for (int k=0;k<6;k++) if (wrappers[k]) CFRelease(wrappers[k]);
    if (previous) CVPixelBufferRelease(previous);
    if (detail) CVPixelBufferRelease(detail);
    if (image) CVPixelBufferRelease(image);
}
@end

static inline BOOL nv12Surface(CVPixelBufferRef image,CMVideoDimensions dim) {
    return image && CVPixelBufferGetWidth(image)==(size_t)dim.width && CVPixelBufferGetHeight(image)==(size_t)dim.height &&
        CVPixelBufferGetPlaneCount(image)==2 && CVPixelBufferGetPixelFormatType(image)==
            kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
}
static inline BOOL mapPlanes(MetalFrame *frame,CVMetalTextureCacheRef cache,
                            CVPixelBufferRef image,unsigned first) {
    for (int i=0;i<2;i++) {
        frame->wrappers[first+i]=texture(cache,image,i);
        if (![frame plane:first+i]) return NO;
    }
    return YES;
}

// Only on the serial render queue. Keep one decoded surface and one
// auxiliary surface. Pointer equality is valid while the owner is retained.
// A skipped render or IDR change falls back to mapping the actual planes.
@interface PlanePair : NSObject {
    CVPixelBufferRef _image;
    CVMetalTextureRef _textures[2];
}
- (BOOL)restoreInto:(MetalFrame *)frame image:(CVPixelBufferRef)img at:(unsigned)first;
- (void)save:(MetalFrame *)frame image:(CVPixelBufferRef)img at:(unsigned)first;
- (void)clear;
@end
@implementation PlanePair
- (BOOL)restoreInto:(MetalFrame *)frame image:(CVPixelBufferRef)img at:(unsigned)first {
    if (!img || _image!=img) return NO;
    for (int i=0;i<2;i++) frame->wrappers[first+i]=(CVMetalTextureRef)CFRetain(_textures[i]);
    return YES;
}
- (void)clear {
    for (int i=0;i<2;i++) if (_textures[i]) { CFRelease(_textures[i]); _textures[i]=NULL; }
    if (_image) { CVPixelBufferRelease(_image); _image=NULL; }
}
- (void)save:(MetalFrame *)frame image:(CVPixelBufferRef)img at:(unsigned)first {
    if (_image==img) return;
    [self clear];
    if (!img || !frame->wrappers[first] || !frame->wrappers[first+1]) return;
    _image=CVPixelBufferRetain(img);
    for (int i=0;i<2;i++) _textures[i]=(CVMetalTextureRef)CFRetain(frame->wrappers[first+i]);
}
- (void)dealloc { [self clear]; }
@end

static inline BOOL matchPlanes(MetalFrame *frame,id<MTLComputePipelineState> compare,
                               id<MTLRenderPipelineState> graphics,id<MTLCommandBuffer> command,CVMetalTextureCacheRef cache,
                               NSMutableArray *pool,PlanePair *prior,PlanePair *side,BOOL offline) {
    if (!frame->detail || (!compare && !graphics)) return NO;
    unsigned width=(unsigned)CVPixelBufferGetWidth(frame->image);
    unsigned height=(unsigned)CVPixelBufferGetHeight(frame->image);
    if (!grid_version(width,height) || CVPixelBufferGetWidth(frame->detail)!=width ||
        CVPixelBufferGetHeight(frame->detail)!=height/3) return NO;
    unsigned tiles=((width+63)/64)*((height+31)/32);
    BOOL hit=[side restoreInto:frame image:frame->detail at:2];
    if (!hit && !mapPlanes(frame,cache,frame->detail,2)) return NO;
    if (!hit) [side save:frame image:frame->detail at:2];
    if (pool) {
        frame->maskLease=[[TileMask alloc] initWithDevice:command.device pool:pool];
        if (!frame->maskLease) return NO;
        frame->valid=frame->maskLease->buffer;
    } else {
        frame->valid=[command.device newBufferWithLength:((RM10MaxTiles+3)&~3u) options:MTLResourceStorageModeShared];
    }
    id<MTLBuffer> valid=frame->valid;
    if (!valid) return NO;
    // The lease may have been returned by a larger frame. Include atomic padding.
    memset((uint8_t *)valid.contents+tiles,0,valid.length-tiles);
    if (!frame->previous || graphics) {
        uint8_t *bits=valid.contents;
        for (unsigned i=0;i<tiles;i++) bits[i]=grid_has(frame->mask,i);
        if (!frame->previous) return YES;
    }
    BOOL old=[prior restoreInto:frame image:frame->previous at:4];
    if (!old && !mapPlanes(frame,cache,frame->previous,4)) return NO;
    if (offline && prior) stamp('X',frame->number,nowUS(),(unsigned)old+2*hit);
    if (graphics) {
        MTLRenderPassDescriptor *empty=[MTLRenderPassDescriptor renderPassDescriptor];
        empty.renderTargetWidth=1; empty.renderTargetHeight=1;
        empty.defaultRasterSampleCount=1;
        id<MTLRenderCommandEncoder> pass=[command renderCommandEncoderWithDescriptor:empty];
        if (!pass) return NO;
        [pass setRenderPipelineState:graphics];
        [pass setVertexTexture:[frame plane:0] atIndex:0];
        [pass setVertexTexture:[frame plane:1] atIndex:1];
        [pass setVertexTexture:[frame plane:4] atIndex:2];
        [pass setVertexTexture:[frame plane:5] atIndex:3];
        [pass setVertexBytes:frame->mask length:RM10MaxMask atIndex:0];
        [pass setVertexBuffer:valid offset:0 atIndex:1];
        [pass drawPrimitives:MTLPrimitiveTypePoint vertexStart:0 vertexCount:tiles*32];
        [pass endEncoding];
        return YES;
    }
    id<MTLComputeCommandEncoder> enc=[command computeCommandEncoder];
    if (!enc) return NO;
    [enc setComputePipelineState:compare];
    [enc setTexture:[frame plane:0] atIndex:0];
    [enc setTexture:[frame plane:1] atIndex:1];
    [enc setTexture:[frame plane:4] atIndex:2];
    [enc setTexture:[frame plane:5] atIndex:3];
    [enc setBytes:frame->mask length:RM10MaxMask atIndex:0];
    [enc setBuffer:valid offset:0 atIndex:1];
    [enc dispatchThreadgroups:MTLSizeMake(tiles,1,1) threadsPerThreadgroup:MTLSizeMake(32,1,1)];
    [enc endEncoding];
    return YES;
}
