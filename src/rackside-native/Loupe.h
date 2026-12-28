// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Metal/Metal.h>
#include <simd/simd.h>

// Pointer in top-left video coordinates and the displayed dimensions in
// points. One atomic load per frame. The pointer and its HID map never move.
static inline uint64_t PZLensPosition(CGPoint uv,CGSize size) {
    if (!(uv.x>=0 && uv.x<=1 && uv.y>=0 && uv.y<=1 && size.width>=100 && size.height>=80)) return 0;
    return (uint64_t)llround(uv.x*65535) | ((uint64_t)llround(uv.y*65535)<<16) |
        ((uint64_t)MIN(65535,round(size.width))<<32) | ((uint64_t)MIN(65535,round(size.height))<<48);
}
typedef struct { simd_float4 rect,sample; simd_float2 points; } PZLens;
static inline PZLens PZLensAt(uint64_t packed) {
    if (!packed) return (PZLens){0};
    float x=(packed&65535)/65535.f,y=((packed>>16)&65535)/65535.f;
    float w=(packed>>32)&65535,h=packed>>48;
    float width=fminf(316,w*.65f),height=fminf(162,h*.36f);
    float left=fminf(w-width-5,fmaxf(5,x*w-width*.5f));
    float top=y*h>height+30 ? y*h-height-22 : y*h+22;
    top=fminf(h-height-5,fmaxf(5,top));
    float dw=width/w,dh=height/h;
    // Clamp the source region, not individual samples, near image edges.
    float startX=fmaxf(0,fminf(1-dw*.5f,x-dw*.25f));
    float startY=fmaxf(0,fminf(1-dh*.5f,y-dh*.25f));
    return (PZLens){{left/w,top/h,dw,dh},{startX,startY,dw*.5f,dh*.5f},{width,height}};
}
static inline void PZDrawLoupe(id<MTLRenderCommandEncoder> enc,id<MTLRenderPipelineState> pipeline,
                                id<MTLTexture> y,id<MTLTexture> uv,uint64_t packed) {
    PZLens lens=PZLensAt(packed);
    [enc setRenderPipelineState:pipeline];
    [enc setVertexBytes:&lens length:sizeof(lens) atIndex:0];
    // Slots 0 and 1 belong to the tile mask and image settings.
    [enc setFragmentBytes:&lens length:sizeof(lens) atIndex:2];
    [enc setFragmentTexture:y atIndex:0];
    [enc setFragmentTexture:uv atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}
