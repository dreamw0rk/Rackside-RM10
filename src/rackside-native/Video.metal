// SPDX-License-Identifier: GPL-3.0-or-later
#include <metal_stdlib>
using namespace metal;
struct Raster { float4 pos [[position]]; float2 uv; };

vertex Raster plane(uint id [[vertex_id]]) {
    float2 p = float2((id<<1)&2, id&2);
    return {float4(p*float2(2,-2)+float2(-1,1),0,1),p};
}

// Eight-bit UNORM values remain distinct in half precision.
inline bool rowChanged(texture2d<half,access::read> y,texture2d<half,access::read> uv,
                       texture2d<half,access::read> oldY,texture2d<half,access::read> oldUV,uint2 c) {
    uint2 p=c*2;
    bool diff=any(uv.read(c).rg!=oldUV.read(c).rg);
    diff |= y.read(p).r!=oldY.read(p).r;
    diff |= y.read(p+uint2(1,0)).r!=oldY.read(p+uint2(1,0)).r;
    diff |= y.read(p+uint2(0,1)).r!=oldY.read(p+uint2(0,1)).r;
    diff |= y.read(p+uint2(1,1)).r!=oldY.read(p+uint2(1,1)).r;
    return diff;
}

// Exactly one SIMD group per tile, one lane per pair of horizontal pixels.
// Both 8-bit NV12 planes must match, including the last row and column.
// All 256 UNORM8 values are distinct when converted to half.
kernel void compare422(texture2d<half,access::read> y [[texture(0)]],
                       texture2d<half,access::read> uv [[texture(1)]],
                       texture2d<half,access::read> lastY [[texture(2)]],
                       texture2d<half,access::read> lastUV [[texture(3)]],
                       constant uchar *eligible [[buffer(0)]],
                       device uchar *valid [[buffer(1)]],
                       uint tile [[threadgroup_position_in_grid]],
                       uint lane [[thread_index_in_simdgroup]]) {
    bool good=(eligible[tile/8] & (1u<<(tile%8)))!=0;
    uint2 base=uint2((tile%36)*32+lane,(tile/36)*16);
    if (good) {
        for (uint r=0;r<16;r++) {
            uint2 c=base+uint2(0,r);
            bool diff=rowChanged(y,uv,lastY,lastUV,c);
            if (simd_any(diff)) { good=false; break; }
        }
    }
    if (!lane) valid[tile]=good;
}

inline float4 rgb709(float y, float2 chroma) {
    float luma = (y * 255 - 16) / 219;
    float2 c = (chroma * 255 - 128) / 224;
    return float4(luma + float3(1.5748*c.y, -0.187324*c.x - 0.468124*c.y, 1.8556*c.x), 1);
}
constexpr sampler linearS(coord::normalized, filter::linear, address::clamp_to_edge);
constexpr sampler pointS(coord::normalized, filter::nearest, address::clamp_to_edge);
fragment float4 convert709(Raster v [[stage_in]], texture2d<float> y [[texture(0)]],
                           texture2d<float> uv [[texture(1)]]) {
    return rgb709(y.sample(linearS,v.uv).r,uv.sample(pointS,v.uv).rg);
}

// Residual rows 0..479 are separated Cb/Cr in the auxiliary Y texture.
// Rows 480..719 are interleaved in UV. Saturate before the RGB transform.
inline float2 restore422(uint2 p,texture2d<float,access::read> uv,
                         texture2d<float,access::read> auxY,texture2d<float,access::read> auxUV,
                         const device uchar *valid) {
    uint2 c=p/2;
    float2 base=uv.read(c).rg;
    if (!valid[(p.y/32)*36+p.x/64]) return base;
    float2 aux=c.y<480 ? float2(auxY.read(c).r,auxY.read(c+uint2(1152,0)).r)
                       : auxUV.read(c-uint2(0,480)).rg;
    float2 detail=aux-128.f/255.f;
    return saturate((p.y&1) ? base-detail : base+detail);
}
fragment float4 composite422(Raster v [[stage_in]], texture2d<float,access::read> y [[texture(0)]],
                             texture2d<float,access::read> uv [[texture(1)]],
                             texture2d<float,access::read> auxY [[texture(2)]],
                             texture2d<float,access::read> auxUV [[texture(3)]],
                             const device uchar *valid [[buffer(0)]]) {
    uint2 p=uint2(v.pos.xy);
    return rgb709(y.read(p).r,restore422(p,uv,auxY,auxUV,valid));
}

// Variant for Apple GPUs: use the graphics queue for both passes. The
// vertex-only prepass emits no pixels. An atomic AND clears one byte for
// a rejected tile. Neighbouring tiles may share a 32-bit word.
vertex void rejectChanged(texture2d<half,access::read> y [[texture(0)]],
                          texture2d<half,access::read> uv [[texture(1)]],
                          texture2d<half,access::read> lastY [[texture(2)]],
                          texture2d<half,access::read> lastUV [[texture(3)]],
                          constant uchar *eligible [[buffer(0)]],
                          device atomic_uint *valid [[buffer(1)]],
                          uint id [[vertex_id]]) {
    uint tile=id/32;
    if (!(eligible[tile/8] & (1u<<(tile%8)))) return;
    uint2 base=uint2((tile%36)*32+id%32,(tile/36)*16);
    for (uint r=0;r<16;r++) {
        uint2 c=base+uint2(0,r);
        bool diff=rowChanged(y,uv,lastY,lastUV,c);
        if (diff) {
            atomic_fetch_and_explicit(&valid[tile/4],~(1u<<((tile%4)*8)),memory_order_relaxed);
            return;
        }
    }
}

// The RGB888 lab sender stores a vertical delta in auxiliary UV and two
// horizontal deltas in auxiliary Y. Saturate after EACH axis, like join4.
// A bit in the current AU enables a 64x32 tile, in a grid matching the decoded width.
inline float2 restore444(uint2 p,texture2d<float,access::read> uv,
                         texture2d<float,access::read> auxY,texture2d<float,access::read> auxUV,
                         constant uchar *mask) {
    uint tile=(p.y/32)*(auxY.get_width()/64)+p.x/64;
    uint2 c=p/2;
    float2 base=uv.read(c).rg;
    if (!(mask[tile/8]&(1u<<(tile%8)))) return base;
    float2 dv=auxUV.read(c).rg-128.f/255.f;
    float2 row=saturate((p.y&1) ? base-dv : base+dv);
    float2 dh=float2(auxY.read(uint2(c.x,p.y)).r,auxY.read(uint2(c.x+auxY.get_width()/2,p.y)).r)-128.f/255.f;
    return saturate((p.x&1) ? row-dh : row+dh);
}
fragment float4 composite444(Raster v [[stage_in]], texture2d<float,access::read> y [[texture(0)]],
                             texture2d<float,access::read> uv [[texture(1)]],
                             texture2d<float,access::read> auxY [[texture(2)]],
                             texture2d<float,access::read> auxUV [[texture(3)]],
                             constant uchar *mask [[buffer(0)]]) {
    uint2 p=uint2(v.pos.xy);
    return rgb709(y.read(p).r,restore444(p,uv,auxY,auxUV,mask));
}
