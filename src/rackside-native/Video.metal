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
    if (c.x>=uv.get_width() || c.y>=uv.get_height()) return false;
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
    uint cols=(y.get_width()+63)/64;
    uint2 base=uint2((tile%cols)*32+lane,(tile/cols)*16);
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

// First two thirds of the residual rows are separated Cb/Cr in the auxiliary Y texture.
// Remaining rows are interleaved in UV. Saturate before the RGB transform.
inline float2 restore422(uint2 p,texture2d<float,access::read> uv,
                         texture2d<float,access::read> auxY,texture2d<float,access::read> auxUV,
                         const device uchar *valid) {
    uint2 c=p/2;
    float2 base=uv.read(c).rg;
    if (!valid[(p.y/32)*((uv.get_width()+31)/32)+p.x/64]) return base;
    float2 aux=c.y<auxY.get_height() ? float2(auxY.read(c).r,auxY.read(c+uint2(auxY.get_width()/2,0)).r)
                       : auxUV.read(c-uint2(0,auxY.get_height())).rg;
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
    uint cols=(y.get_width()+63)/64;
    uint2 base=uint2((tile%cols)*32+id%32,(tile/cols)*16);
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

// HDMI has no separate pointer plane. Match only near recently transmitted
// absolute coordinates. No frame history, no feedback to the HID channel.
// Probe in decoded pixels even if the destination is upscaled. One
// thread per (point, shape, scale, offset), newest location first.
struct PointerArea {
    int2 top;
    int2 extent;
    int scale4;
    uint shape;
};
inline PointerArea pointerArea(constant int2 *points, uint id) {
    uint shape=(id/125)%3;
    int scale4=4+int((id/25)%5);
    int2 dims=shape==0?int2(12,19):shape==1?int2(7,15):int2(15,15);
    int2 extent=(dims*scale4+3)/4;
    int2 top=points[id/375]+int2(id%5,(id/5)%5)-2;
    if (shape!=0) top-=extent/2;
    return {top,extent,scale4,shape};
}
// The triangle, notch and tilted stem of an outlined desktop arrow.
// Avoid replacing a bounding box full of unrelated pixels.
constant ushort arrowRows[]={
    1,3,7,15,31,63,127,255,511,1023,2047,4095,
    4095,127,247,243,481,480,192
};
inline bool pointerShape(int2 p,uint shape) {
    if (shape==1) return all(p>=0) && p.x<7 && p.y<15 && (p.x==3 || p.y==0 || p.y==14);
    if (shape==2) return all(p>=0) && all(p<15) && (p.x==7 || p.y==7);
    if (any(p<0) || p.x>=12 || p.y>=19) return false;
    return (arrowRows[p.y] & (1u<<p.x))!=0;
}
kernel void pointerProbe(texture2d<float,access::read> y [[texture(0)]],
                         texture2d<float,access::read> uv [[texture(1)]],
                         constant int2 *points [[buffer(0)]],
                         device atomic_uint *best [[buffer(1)]],
                         uint id [[thread_position_in_grid]]) {
    PointerArea a=pointerArea(points,id);
    int2 origin=a.top, end=origin+a.extent;
    if (any(origin<3) || any(end+3>int2(y.get_width(),y.get_height()))) return;
    // Accept either polarity. Require both the vertical and diagonal
    // edges to have the same polarity and a high-contrast interior.
    float scale=float(a.scale4)*.25f;
    uint2 ref=uint2(origin-3);
    float bg=y.read(ref).r;
    float2 color=uv.read(ref/2).rg;
    if (a.shape!=0) {
        // Require both tips and the centre. A single caret, thin rule or
        // busy text background must never get painted over.
        int cx=a.shape==1?3:7;
        int2 mid=int2((int2(cx,7)*2+1)*a.scale4/8);
        float fg=y.read(uint2(origin+mid)).r;
        if (abs(fg-bg)<.40f) return;
        for (int r=0;r<=14;r+=14) {
            int v=(2*r+1)*a.scale4/8;
            if (abs(y.read(uint2(origin+int2(mid.x,v))).r-fg)>.18f) return;
        }
        for (int j=-2;j<a.extent.y+2;j++) for (int i=-2;i<a.extent.x+2;i++) {
            uint2 q=uint2(origin+int2(i,j));
            bool ink=i>=0 && j>=0 && pointerShape((int2(i,j)*4+2)/a.scale4,a.shape);
            float v=y.read(q).r;
            if (ink) {
                if (abs(v-fg)>.20f || any(abs(uv.read(q/2).rg-.502f)>.15f)) return;
            } else if (abs(v-bg)>.05f || any(abs(uv.read(q/2).rg-color)>.075f)) return;
        }
        atomic_fetch_min_explicit(best,id,memory_order_relaxed);
        return;
    }
    int polarity=0;
    for (int r=4;r<=10;r+=2) {
        int at=int((r+.5f)*scale);
        uint2 p=uint2(origin)+uint2(0,at);
        float inside=y.read(p+uint2(int(2.5f*scale),0)).r;
        float left=y.read(p).r;
        float right=y.read(p+uint2(at,0)).r;
        float inner=y.read(p+uint2(int((r-.5f)*scale),0)).r;
        if (!polarity) polarity=inside>left?1:-1;
        if ((inside-left)*polarity<.52f || (inside-right)*polarity<.45f ||
            (inner-right)*polarity<.32f) return;
    }
    // At 2x the same diagonal can match a row early on a dark field.
    // Anchor the interior at both ends so a wide stroke cannot shift it.
    int2 stemPixel=int2(ceil(float2(6,17)*scale-.5f));
    int2 stemBase=origin+stemPixel;
    if (a.scale4==8) {
        float body=y.read(uint2(stemBase)).r;
        if ((body-y.read(uint2(stemBase+int2(0,2))).r)*polarity<.40f ||
            (y.read(uint2(stemBase+int2(0,1))).r-y.read(uint2(stemBase+int2(0,2))).r)*polarity<.40f) return;
    }
    uint foreground=0,stem=0;
    for (int j=-2;j<a.extent.y+2;j++) {
        for (int i=-2;i<a.extent.x+2;i++) {
            uint2 q=uint2(origin+int2(i,j));
            int2 u=int2(i,j);
            if (i>=0 && j>=0) u=(u*4+2)/a.scale4;
            float v=y.read(q).r;
            if (pointerShape(u,a.shape)) {
                if (abs(v-bg)>.22f) {
                    foreground++;
                    if (u.y>=14 && u.x>=5) stem++;
                }
                // Reject colored icons and patterned interiors.
                if (any(abs(uv.read(q/2).rg-.502f)>.15f)) return;
            } else if (abs(v-bg)>.05f || any(abs(uv.read(q/2).rg-color)>.075f)) return;
        }
    }
    if (foreground<23 || stem<4) return;
    atomic_fetch_min_explicit(best,id,memory_order_relaxed);
}
struct PointerRaster {
    float4 pos [[position]];
    float2 pixel;
    uint shape [[flat]];
    int scale4 [[flat]];
    float4 background [[flat]];
};
vertex PointerRaster pointerQuad(uint index [[vertex_id]], constant int2 *points [[buffer(0)]],
                                 const device uint &best [[buffer(1)]],
                                 texture2d<float,access::read> y [[texture(0)]],
                                 texture2d<float,access::read> uv [[texture(1)]]) {
    if (best==0xffffffffu) return {float4(2,2,0,1),float2(0),0,4,float4(0)};
    PointerArea a=pointerArea(points,best);
    float2 xy=float2(index&1,index>>1)*float2(a.extent);
    float2 p=(xy+float2(a.top))/float2(y.get_width(),y.get_height());
    uint2 ref=uint2(a.top-3);
    return {float4(p*float2(2,-2)+float2(-1,1),0,1),xy,a.shape,a.scale4,
            rgb709(y.read(ref).r,uv.read(ref/2).rg)};
}
fragment float4 pointerCover(PointerRaster in [[stage_in]]) {
    int2 pixel=int2(in.pixel);
    if (!pointerShape((pixel*4+2)/in.scale4,in.shape)) discard_fragment();
    return in.background;
}

// Prizma: all filtering is on the decoded grid, before Retina scaling.
// The maximum step is six video levels. Ignore quantisation noise and
// prevent ringing outside the local envelope or outside video black/white.
inline float textY(texture2d<float,access::read> y,uint2 p,uint options) {
    float a=y.read(p).r;
    if (!(options&255)) return a;
    uint2 hi=uint2(y.get_width()-1,y.get_height()-1);
    float4 n=float4(y.read(uint2(p.x?p.x-1:0,p.y)).r,y.read(uint2(min(p.x+1,hi.x),p.y)).r,
                    y.read(uint2(p.x,p.y?p.y-1:0)).r,y.read(uint2(p.x,min(p.y+1,hi.y))).r);
    float lo=min(a,min(min(n.x,n.y),min(n.z,n.w)));
    float top=max(a,max(max(n.x,n.y),max(n.z,n.w)));
    float amount=smoothstep(6.f/255,28.f/255,top-lo)*float(options&255)*.01f;
    float step=clamp((a-dot(n,float4(.25f)))*amount,-6.f/255,6.f/255);
    return clamp(a+step,min(a,max(lo,16.f/255)),max(a,min(top,235.f/255)));
}
// Pixel centres at +/- 1/4 of the chroma sampling period. Reduce the
// contribution across a luma edge. A rejected tile can only use base UV.
inline float edgeWeight(texture2d<float,access::read> y,uint2 p,uint2 q) {
    return .25f*(1.f-smoothstep(6.f/255,52.f/255,abs(y.read(p).r-y.read(q).r)));
}
inline uint2 nextUV(texture2d<float,access::read> y,uint2 p) {
    return uint2((p.x&1)?min(p.x+1,y.get_width()-1):(p.x?p.x-1:0),
                 (p.y&1)?min(p.y+1,y.get_height()-1):(p.y?p.y-1:0));
}
inline float2 smoothUV(texture2d<float,access::read> y,texture2d<float,access::read> uv,uint2 p) {
    uint2 q=nextUV(y,p),h=uint2(q.x,p.y),v=uint2(p.x,q.y);
    float wx=edgeWeight(y,p,h),wy=edgeWeight(y,p,v);
    return mix(mix(uv.read(p/2).rg,uv.read(h/2).rg,wx),
               mix(uv.read(v/2).rg,uv.read(q/2).rg,wx*4.f*edgeWeight(y,p,q)),wy);
}
fragment float4 text420(Raster v [[stage_in]],texture2d<float,access::read> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],constant uint &opts [[buffer(1)]]) {
    uint2 p=uint2(v.pos.xy);
    // The optional CPU reference supplies packed, full-height 4:2:2.
    if (uv.get_height()==y.get_height()) {
        uint2 q=uint2(nextUV(y,p).x,p.y);
        float2 c=uv.read(uint2(p.x/2,p.y)).rg;
        if (opts&256) c=mix(c,uv.read(uint2(q.x/2,p.y)).rg,edgeWeight(y,p,q));
        return rgb709(textY(y,p,opts),c);
    }
    return rgb709(textY(y,p,opts),(opts&256)?smoothUV(y,uv,p):uv.read(p/2).rg);
}
fragment float4 text422(Raster v [[stage_in]],texture2d<float,access::read> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],texture2d<float,access::read> ay [[texture(2)]],
                       texture2d<float,access::read> au [[texture(3)]],const device uchar *valid [[buffer(0)]],
                       constant uint &opts [[buffer(1)]]) {
    uint2 p=uint2(v.pos.xy);
    float2 c=restore422(p,uv,ay,au,valid);
    if (opts&256) {
        uint row=(p.y/32)*((uv.get_width()+31)/32);
        uint2 q=uint2(nextUV(y,p).x,p.y);
        if (!valid[row+p.x/64]) c=smoothUV(y,uv,p);
        else if (valid[row+q.x/64]) c=mix(c,restore422(q,uv,ay,au,valid),edgeWeight(y,p,q));
    }
    return rgb709(textY(y,p,opts),c);
}
fragment float4 text444(Raster v [[stage_in]],texture2d<float,access::read> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],texture2d<float,access::read> ay [[texture(2)]],
                       texture2d<float,access::read> au [[texture(3)]],constant uchar *mask [[buffer(0)]],
                       constant uint &opts [[buffer(1)]]) {
    uint2 p=uint2(v.pos.xy);
    uint tile=(p.y/32)*(ay.get_width()/64)+p.x/64;
    float2 c=(opts&256) && !(mask[tile/8]&(1u<<(tile%8))) ? smoothUV(y,uv,p) : restore444(p,uv,ay,au,mask);
    return rgb709(textY(y,p,opts),c);
}
fragment float4 presentScaled(Raster v [[stage_in]],texture2d<float> bgra [[texture(0)]]) {
    return bgra.sample(linearS,v.uv);
}

// Local 2x inspection lens. Uses the original decoded source even when
// MetalFX or pixel-perfect presentation changes the output resolution.
struct Lens { float4 rect, sampleBox; float2 points; };
vertex Raster lensQuad(uint id [[vertex_id]],constant Lens& lens [[buffer(0)]]) {
    float2 uv=float2(id&1,id>>1);
    float2 p=lens.rect.xy+uv*lens.rect.zw;
    return {float4(p*float2(2,-2)+float2(-1,1),0,1),uv};
}
fragment float4 lensColor(Raster v [[stage_in]],constant Lens& lens [[buffer(0)]],
                          texture2d<float> y [[texture(0)]],texture2d<float> uv [[texture(1)]]) {
    float2 d=abs(v.uv-.5)*lens.points-lens.points*.5+13.;
    float edge=length(max(d,float2(0)))+min(max(d.x,d.y),0.f)-13.;
    if (edge>0.) discard_fragment();
    if (edge> -1.5) return float4(.10,.13,.17,1.);
    if (edge> -3.) return float4(.36,.81,1.,1.);
    float2 p=lens.sampleBox.xy+v.uv*lens.sampleBox.zw;
    return rgb709(y.sample(linearS,p).r,uv.sample(linearS,p).rg);
}
