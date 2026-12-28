// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Metal/Metal.h>
#include "PointerTime.h"

// The original two words remain the only inputs to shape timing. The
// range guards the visual path against conflicting strict silhouettes.
// Only the per-frame GPU plan can draw; no AppKit cursor is overlaid.
typedef struct { uint32_t visual,timingOnly,first,last; } RNPointerHit;
static inline RNPointerHit RNEmptyPointerHit(void) {
    return (RNPointerHit){UINT32_MAX,UINT32_MAX,UINT32_MAX,0};
}
static inline uint32_t RNTimingHit(RNPointerHit result) {
    return result.visual!=UINT32_MAX ? result.visual : result.timingOnly;
}
static inline void RNProbePointer(id<MTLComputeCommandEncoder> encoder,id<MTLComputePipelineState> probe,
                                   id<MTLTexture> y,id<MTLTexture> uv,const RNPoint *points,
                                   unsigned count,id<MTLBuffer> hit,BOOL measure){
    *(RNPointerHit *)hit.contents=RNEmptyPointerHit();
    uint32_t timing=measure?1:0;
    [encoder setComputePipelineState:probe];
    [encoder setTexture:y atIndex:0];
    [encoder setTexture:uv atIndex:1];
    [encoder setBytes:points length:count*sizeof(*points) atIndex:0];
    [encoder setBuffer:hit offset:0 atIndex:1];
    [encoder setBytes:&timing length:sizeof(timing) atIndex:2];
    [encoder dispatchThreads:MTLSizeMake(count*RNPointerVariants,1,1)
        threadsPerThreadgroup:MTLSizeMake(probe.threadExecutionWidth,1,1)];
}
static inline BOOL RNProbeChange(id<MTLComputeCommandEncoder> encoder,id<MTLComputePipelineState> probe,
                                  id<MTLTexture> current,id<MTLTexture> prior,const RNPoint *points,
                                  unsigned count,id<MTLBuffer> hit) {
    if (!probe || !current || !prior || !count || count>RNPointerCapacity ||
        prior.width!=current.width || prior.height!=current.height ||
        hit.length<sizeof(RNPointerHit)+count*sizeof(RNMotionScore)) return NO;
    [encoder setComputePipelineState:probe];
    [encoder setTexture:current atIndex:0];
    [encoder setTexture:prior atIndex:1];
    [encoder setBytes:points length:count*sizeof(*points) atIndex:0];
    [encoder setBuffer:hit offset:sizeof(RNPointerHit) atIndex:1];
    [encoder dispatchThreadgroups:MTLSizeMake(count,1,1)
        threadsPerThreadgroup:MTLSizeMake(probe.threadExecutionWidth,1,1)];
    return YES;
}
enum { RNArrowOffset=sizeof(RNPointerHit)+RNPointerCapacity*sizeof(RNMotionScore),
       RNPlanOffset=RNArrowOffset+sizeof(RNArrowResult),
       RNHitBufferSize=RNPlanOffset+sizeof(RNPointerPlan) };
_Static_assert(sizeof(RNPointerPlan)==64 && RNPlanOffset%16==0,"Pointer plan layout");
_Static_assert(__builtin_offsetof(RNArrowResult,candidates)==16,"Metal candidate offset");
static inline RNPointerPlan *RNPlan(id<MTLBuffer> hit) {
    return (RNPointerPlan *)((uint8_t *)hit.contents+RNPlanOffset);
}
_Static_assert(sizeof(RNArrowContour)==108*sizeof(uint32_t),"Metal contour stride");
static inline RNArrowResult *RNArrowOutput(id<MTLBuffer> hit) {
    return (RNArrowResult *)((uint8_t *)hit.contents+RNArrowOffset);
}
static inline BOOL RNProbeLocalArrow(id<MTLComputeCommandEncoder> e,id<MTLComputePipelineState> pipeline,
                                    id<MTLTexture> y,id<MTLTexture> uv,const RNPoint *points,
                                    unsigned count,id<MTLBuffer> hit,const RNPointerBatch *batch) {
    if (!pipeline || pipeline.maxTotalThreadsPerThreadgroup<64 || !batch->fast || !batch->cover ||
        hit.length<RNHitBufferSize || !count || count>RNPointerCapacity) return NO;
    RNArrowResult *output=RNArrowOutput(hit);
    output->winner=output->minOrigin=UINT32_MAX;
    output->maxOrigin=0;
    [e setComputePipelineState:pipeline];
    [e setTexture:y atIndex:0];
    [e setTexture:uv atIndex:1];
    [e setBytes:points length:count*sizeof(*points) atIndex:0];
    [e setBuffer:hit offset:RNArrowOffset atIndex:1];
    uint32_t signature=batch->priorKind==RNContourArrow ? batch->signature : 0;
    RNArrowLocation reference=batch->priorKind==RNContourArrow ? batch->reference : (RNArrowLocation){0};
    [e setBytes:&signature length:sizeof(signature) atIndex:2];
    [e setBytes:&reference length:sizeof(reference) atIndex:3];
    [e dispatchThreadgroups:MTLSizeMake(count,1,1) threadsPerThreadgroup:MTLSizeMake(64,1,1)];
    return YES;
}
// Independent GPU writes occupy disjoint ranges: strict hit, motion
// scores and fitted contours. The plan must run in a subsequent encoder
// on this same command buffer, using the normal tracked shared buffer.
_Static_assert(sizeof(RNPointerHit)==16 && sizeof(RNMotionScore)==8,"Pointer result layout");
typedef struct { BOOL started,flex,compared; } RNPointerProbes;
static inline RNPointerProbes RNProbeFrame(id<MTLCommandBuffer> command,
        id<MTLComputePipelineState> strict,id<MTLComputePipelineState> contour,
        id<MTLComputePipelineState> changes,id<MTLTexture> y,id<MTLTexture> uv,
        id<MTLTexture> prior,const RNPoint *points,unsigned count,id<MTLBuffer> hit,
        const RNPointerBatch *batch) {
    RNPointerProbes jobs={0};
    if (!command || !strict || !y || !uv || !points || !batch ||
        !count || count>RNPointerCapacity || hit.length<RNHitBufferSize) return jobs;
    id<MTLComputeCommandEncoder> e=[command computeCommandEncoderWithDispatchType:MTLDispatchTypeConcurrent];
    if (!e) e=[command computeCommandEncoder];
    if (!e) return jobs;
    RNProbePointer(e,strict,y,uv,points,count,hit,batch->enabled);
    jobs.started=YES;
    jobs.flex=batch->fast && RNProbeLocalArrow(e,contour,y,uv,points,count,hit,batch);
    jobs.compared=batch->enabled && prior && RNProbeChange(e,changes,y,prior,points,count,hit);
    [e endEncoding];
    return jobs;
}
static inline BOOL RNPlanPointer(id<MTLCommandBuffer> command,id<MTLComputePipelineState> pipeline,
                                 id<MTLTexture> y,id<MTLTexture> uv,const RNPoint *points,unsigned count,
                                 id<MTLBuffer> hit,const RNPointerBatch *batch,BOOL flex) {
    if (!pipeline || pipeline.maxTotalThreadsPerThreadgroup<64 || !batch->cover ||
        hit.length<RNHitBufferSize || !count || count>RNPointerCapacity || !y || !uv) return NO;
    *RNPlan(hit)=(RNPointerPlan){0};
    if (!flex) RNArrowOutput(hit)->winner=UINT32_MAX;
    uint32_t params[4]={count,batch->signature,batch->priorKind,flex?1u:0u};
    id<MTLComputeCommandEncoder> e=[command computeCommandEncoder];
    if (!e) return NO;
    [e setComputePipelineState:pipeline];
    [e setTexture:y atIndex:0];[e setTexture:uv atIndex:1];
    [e setBytes:points length:count*sizeof(*points) atIndex:0];
    [e setBuffer:hit offset:0 atIndex:1];
    [e setBuffer:hit offset:RNArrowOffset atIndex:2];
    [e setBuffer:hit offset:RNPlanOffset atIndex:3];
    [e setBytes:params length:sizeof(params) atIndex:4];
    [e setBytes:&batch->reference length:sizeof(batch->reference) atIndex:5];
    [e dispatchThreadgroups:MTLSizeMake(1,1,1) threadsPerThreadgroup:MTLSizeMake(64,1,1)];
    [e endEncoding];
    return YES;
}

// One instanced draw does both halves. A failed or skipped command buffer
// cannot leave a separately animated pointer on top of the last image.
static inline void RNDrawPointer(id<MTLRenderCommandEncoder> e,id<MTLRenderPipelineState> pipeline,
                                 id<MTLTexture> y,id<MTLTexture> uv,id<MTLBuffer> hit,BOOL trim) {
    [e setRenderPipelineState:pipeline];
    uint32_t unsharp=trim?1u:0u;
    [e setVertexBytes:&unsharp length:sizeof(unsharp) atIndex:1];
    [e setVertexBuffer:hit offset:RNPlanOffset atIndex:0];
    [e setFragmentBuffer:hit offset:RNPlanOffset atIndex:0];
    [e setFragmentBuffer:hit offset:RNArrowOffset atIndex:1];
    [e setFragmentTexture:y atIndex:0];
    [e setFragmentTexture:uv atIndex:1];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:2];
}
