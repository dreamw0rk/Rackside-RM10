// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Metal/Metal.h>
#include "Pointer.h"

// The result stays on the GPU until the same-frame cover has been drawn.
// A single optional word of metadata per completion drives the AppKit shape.
static inline void RNProbePointer(id<MTLCommandBuffer> command,id<MTLComputePipelineState> probe,
                                   id<MTLTexture> y,id<MTLTexture> uv,const RNPoint *points,
                                   unsigned count,id<MTLBuffer> hit){
    *(uint32_t *)hit.contents=UINT32_MAX;
    id<MTLComputeCommandEncoder> encoder=[command computeCommandEncoder];
    [encoder setComputePipelineState:probe];
    [encoder setTexture:y atIndex:0];
    [encoder setTexture:uv atIndex:1];
    [encoder setBytes:points length:count*sizeof(*points) atIndex:0];
    [encoder setBuffer:hit offset:0 atIndex:1];
    [encoder dispatchThreads:MTLSizeMake(count*RNPointerVariants,1,1)
        threadsPerThreadgroup:MTLSizeMake(probe.threadExecutionWidth,1,1)];
    [encoder endEncoding];
}
static inline void RNCoverPointer(id<MTLRenderCommandEncoder> encoder,id<MTLRenderPipelineState> cover,
                                   id<MTLTexture> y,id<MTLTexture> uv,const RNPoint *points,
                                   unsigned count,id<MTLBuffer> hit){
    [encoder setRenderPipelineState:cover];
    [encoder setVertexTexture:y atIndex:0];
    [encoder setVertexTexture:uv atIndex:1];
    [encoder setVertexBytes:points length:count*sizeof(*points) atIndex:0];
    [encoder setVertexBuffer:hit offset:0 atIndex:1];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}
