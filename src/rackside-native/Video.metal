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
inline void reportPointer(device atomic_uint *best,uint id,PointerArea a) {
    uint key=uint(a.top.x)|(uint(a.top.y)<<13)|(a.shape<<26)|(uint(a.scale4-4)<<28);
    atomic_fetch_min_explicit(best+2,key,memory_order_relaxed);
    atomic_fetch_max_explicit(best+3,key,memory_order_relaxed);
    atomic_fetch_min_explicit(best,id,memory_order_relaxed);
}
inline int2 pointerCentre(PointerArea a) {
    return (int2(a.shape==1?3:7,7)*2+1)*a.scale4/8;
}
// Reject absent silhouettes in parallel, keeping the exact edge tests.
inline bool possiblePointer(texture2d<float,access::read> y,PointerArea a) {
    int2 origin=a.top, end=origin+a.extent;
    if (any(origin<3) || any(end+3>int2(y.get_width(),y.get_height()))) return false;
    // Accept either polarity. Require both the vertical and diagonal
    // edges to have the same polarity and a high-contrast interior.
    float scale=float(a.scale4)*.25f;
    uint2 ref=uint2(origin-3);
    float bg=y.read(ref).r;
    if (a.shape!=0) {
        // Require both tips and the centre. A single caret, thin rule or
        // busy text background must never get painted over.
        int2 mid=pointerCentre(a);
        float fg=y.read(uint2(origin+mid)).r;
        if (abs(fg-bg)<.40f) return false;
        for (int r=0;r<=14;r+=14) {
            int v=(2*r+1)*a.scale4/8;
            if (abs(y.read(uint2(origin+int2(mid.x,v))).r-fg)>.18f) return false;
        }
        return true;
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
            (inner-right)*polarity<.32f) return false;
    }
    // At 2x the same diagonal can match a row early on a dark field.
    // Anchor the interior at both ends so a wide stroke cannot shift it.
    int2 stemPixel=int2(ceil(float2(6,17)*scale-.5f));
    int2 stemBase=origin+stemPixel;
    if (a.scale4==8) {
        float body=y.read(uint2(stemBase)).r;
        if ((body-y.read(uint2(stemBase+int2(0,2))).r)*polarity<.40f ||
            (y.read(uint2(stemBase+int2(0,1))).r-y.read(uint2(stemBase+int2(0,2))).r)*polarity<.40f) return false;
    }
    return true;
}
kernel void pointerProbe(texture2d<float,access::read> y [[texture(0)]],
                         texture2d<float,access::read> uv [[texture(1)]],
                         constant int2 *points [[buffer(0)]],
                         device atomic_uint *best [[buffer(1)]],
                         constant uint &measure [[buffer(2)]],
                         uint id [[thread_position_in_grid]],
                         uint lane [[thread_index_in_simdgroup]]) {
    // The final SIMD group may be short. Distribute the rectangle
    // over the lanes actually dispatched, including its two-pixel rim.
    uint width=simd_sum(1u);
    uint candidate=possiblePointer(y,pointerArea(points,id)) ? id : 0xffffffffu;
    for (;;) {
        uint test=simd_min(candidate);
        if (test==0xffffffffu) break;
        if (test==id) candidate=0xffffffffu;
        PointerArea a=pointerArea(points,test);
        uint2 ref=uint2(a.top-3);
        float bg=y.read(ref).r;
        float2 color=uv.read(ref/2).rg;
        float fg=a.shape ? y.read(uint2(a.top+pointerCentre(a))).r : 0;
        uint foreground=0,stem=0,ringing=0;
        bool failed=false;
        uint stride=a.extent.x+4;
        for (uint i=lane;i<stride*uint(a.extent.y+4);i+=width) {
            int2 raw=int2(i%stride,i/stride)-2;
            uint2 q=uint2(a.top+raw);
            int2 u=all(raw>=0) ? (raw*4+2)/a.scale4 : raw;
            float v=y.read(q).r;
            float2 tint=uv.read(q/2).rg;
            if (pointerShape(u,a.shape)) {
                if (any(abs(tint-.502f)>.15f) || (a.shape && abs(v-fg)>.20f)) {
                    failed=true;
                    break;
                }
                if (abs(v-bg)>.22f) {
                    foreground++;
                    if (u.y>=14 && u.x>=5) stem++;
                }
            } else {
                float distance=abs(v-bg);
                if (any(abs(tint-color)>.075f) ||
                    (distance>.05f && (a.shape || !measure || distance>.075f))) {
                    failed=true;
                    break;
                }
                if (distance>.05f) ringing++;
            }
        }
        if (simd_any(failed)) continue;
        foreground=simd_sum(foreground);
        stem=simd_sum(stem);
        ringing=simd_sum(ringing);
        if (lane || (!a.shape && (foreground<23 || stem<4))) continue;
        // One or two faint HEVC ringing pixels can contribute only to
        // the timer. Inspect every surviving candidate to catch conflicts.
        if (!ringing) reportPointer(best,test,a);
        else if (ringing<=2 && foreground>=36)
            atomic_fetch_min_explicit(best+1,test,memory_order_relaxed);
    }
}
// Timing only. Look for a compact contrast pattern leaving a previous
// target and appearing at a newer one. Neither result can draw a mask.
// Each threadgroup is one SIMD group and handles one candidate.
struct MovingEdges {
    int2 lo,hi;
    uint n,tip;
};
inline float pointContrast(texture2d<float,access::read> y,uint2 p,float v) {
    float4 neighbors=float4(y.read(p+uint2(2,0)).r,y.read(p-uint2(2,0)).r,
                            y.read(p+uint2(0,2)).r,y.read(p-uint2(0,2)).r);
    float4 d=abs(neighbors-v);
    return max(max(d.x,d.y),max(d.z,d.w));
}
inline void motionEdge(thread MovingEdges &edge,int2 offset) {
    edge.lo=min(edge.lo,offset);
    edge.hi=max(edge.hi,offset);
    edge.n++;
    if (all(abs(offset)<=6)) edge.tip++;
}
inline uint motionScore(MovingEdges edge) {
    int2 lo=int2(simd_min(edge.lo.x),simd_min(edge.lo.y));
    int2 hi=int2(simd_max(edge.hi.x),simd_max(edge.hi.y));
    uint n=simd_sum(edge.n),tip=simd_sum(edge.tip);
    int2 size=hi-lo+1;
    // Reject point noise, a thin blinking caret and large moving regions.
    if (tip<3 || n<10 || n>600 || size.x<4 || size.y<6 || size.x>36 || size.y>42) return 0;
    int2 anchor=abs(lo),center=abs(lo+hi)/2;
    int distance=min(anchor.x+anchor.y,center.x+center.y+2);
    if (distance>12) return 0;
    return 160-uint(distance)*10+min(tip,30u)+min(n,100u)/5;
}
kernel void pointerChanges(texture2d<float,access::read> current [[texture(0)]],
                           texture2d<float,access::read> prior [[texture(1)]],
                           constant int2 *points [[buffer(0)]],
                           device uint2 *scores [[buffer(1)]],
                           uint index [[threadgroup_position_in_grid]],
                           uint lane [[thread_index_in_simdgroup]],
                           uint lanes [[threads_per_simdgroup]]) {
    int2 target=points[index],bounds=int2(current.get_width(),current.get_height());
    MovingEdges added={int2(64),int2(-64),0,0},removed=added;
    uint changes=0,border=0;
    for (uint i=lane;i<48*48;i+=lanes) {
        int2 p=int2(i%48,i/48)-12;
        int2 xy=target+p;
        if (any(xy<2) || any(xy+2>=bounds)) continue;
        uint2 q=uint2(xy);
        float a=prior.read(q).r,b=current.read(q).r;
        if (abs(b-a)<.115f) continue;
        changes++;
        if (any(p<-10) || any(p>33)) border++;
        float oldEdge=pointContrast(prior,q,a);
        float newEdge=pointContrast(current,q,b);
        if (newEdge>.25f && newEdge>oldEdge+.12f) motionEdge(added,p);
        if (oldEdge>.25f && oldEdge>newEdge+.12f) motionEdge(removed,p);
    }
    uint total=simd_sum(changes),perimeter=simd_sum(border);
    uint arrival=motionScore(added),departure=motionScore(removed);
    if (lane==0)
        scores[index]=(total>720 || perimeter>42)?uint2(0):uint2(arrival,departure);
}
// Fast mouse mode, only on an almost uniform surface. A click, the mouse
// timer and the network are never driven by this classifier. One group per
// recent submitted location. Mask the confirmed silhouette pixel by pixel.
struct ArrowCandidate {
    uint x,y,width,height;
    ulong rows[52];
};
struct ArrowPacket { atomic_uint winner,minOrigin,maxOrigin; uint reserved; ArrowCandidate candidates[32]; };
inline ulong expandTwo(ulong bits) {
    bits|=(bits<<1)|(bits>>1);
    return bits|(bits<<1)|(bits>>1);
}
kernel void findLocalArrow(texture2d<float,access::read> y [[texture(0)]],
                           texture2d<float,access::read> uv [[texture(1)]],
                           constant int2 *points [[buffer(0)]],
                           device ArrowPacket &out [[buffer(1)]],
                           constant uint &signature [[buffer(2)]],
                           constant uint4 &last [[buffer(3)]],
                           uint index [[threadgroup_position_in_grid]],
                           uint row [[thread_index_in_threadgroup]],
                           uint lanes [[threads_per_simdgroup]]) {
    int2 origin=points[index]-5;
    if (any(origin<1) || any(origin+int2(40,52)>=int2(y.get_width(),y.get_height()))) return;
    threadgroup ulong strong[52],ink[52],light[52],detail[52],edge[52];
    threadgroup uint2 evidence[52];
    uint2 ref=uint2(origin);
    float bg=y.read(ref).r;
    float2 bgUV=uv.read(ref/2).rg;
    if (row<52) {
        ulong outline=0,bits=0,bright=0,fine=0,rim=0;
        uint invalid=0,anchors=0;
        for (uint x=0;x<40;x++) {
            uint2 q=ref+uint2(x,row);
            float sample=y.read(q).r;
            float d=abs(sample-bg);
            if(sample>bg+.065f) bright|=1ul<<x;
            float2 c=uv.read(q/2).rg;
            // A busy boundary or colored foreground must fall back to HDMI.
            bool tint=any(abs(c-bgUV)>.07f);
            if (x<2 || row<2 || x>=39 || row>=51) {
                if (d>.055f || tint) invalid=1;
            }
            if (tint && any(abs(c-.502f)>.095f)) invalid=1;
            // Half-level cuts keep integer UNORM steps stable at every tone.
            if (d>2.5f/255.0f) bits|=1ul<<x;
            if (d>5.5f/255.0f) fine|=1ul<<x;
            if (d>37.5f/255.f && (sample>=bg || d>(bg-.063f)*.40f)) {
                if (d>.25f) anchors++;
                if (any(abs(c-.502f)>.13f)) invalid=1;
                if (d<=.185f) { rim|=1ul<<x;continue; }
                outline|=1ul<<x;
            }
        }
        strong[row]=outline;
        ink[row]=bits;
        light[row]=bright;
        detail[row]=fine;
        edge[row]=rim;
        evidence[row]=uint2(invalid,anchors);
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    // One SIMD group validates all 52 rows. Every rejection after the
    // handoff is uniform across that group, even for a partial last row.
    if (row>=lanes) return;
    const int stride=int(simd_sum(1u)),first=int(row);
    uint2 votes=0;
    for (int r=first;r<52;r+=stride) votes+=evidence[r];
    votes=simd_sum(votes);
    if (votes.x) return;
    uint anchors=votes.y;
    // Never acquire on faint edges alone. Only a high-contrast body can
    // recruit anti-aliased edge samples within two pixels of the original
    // outline. Do not grow from a previously recruited pixel.
    if (anchors>=23) {
        for (int r=first;r<52;r+=stride) {
            ulong neighbor=strong[r]|strong[max(0,r-1)]|strong[min(51,r+1)]|
                strong[max(0,r-2)]|strong[min(51,r+2)];
            edge[r]&=expandTwo(neighbor);
        }
        simdgroup_barrier(mem_flags::mem_threadgroup);
        for (int r=first;r<52;r+=stride) strong[r]|=edge[r];
    }
    int top=52,bottom=-1,left=40,right=-1;
    unsigned count=0;
    for (int r=first;r<52;r+=stride) {
        ulong bits=strong[r];
        if (bits==0) continue;
        top=min(top,r);bottom=r;
        left=min(left,int(ctz(bits)));
        right=max(right,63-int(clz(bits)));
        count+=popcount(bits);
    }
    left=simd_min(left);right=simd_max(right);
    top=simd_min(top);bottom=simd_max(bottom);
    count=simd_sum(count);
    int w=right-left+1,h=bottom-top+1;
    if (left<3 || top<3 || left>9 || top>12 || w<7 || w>26 || h<12 || h>39 ||
        10*w<4*h || 10*w>9*h || count<23) return;
    int peak=0,stem=0,fail=0,body=0;
    simdgroup_barrier(mem_flags::mem_threadgroup);
    bool reject=false;
    for (int r=first;r<h;r+=stride) {
        ulong bits=strong[top+r];
        if (!bits) { fail++;continue; }
        int lo=int(ctz(bits))-left,hi=63-int(clz(bits))-left;
        int width=hi-lo+1;
        if (r<2 && hi>max(4,w/3)) reject=true;
        // A straight leading edge and a widening diagonal. Exclude
        // disconnected text, vertical carets, icons and selection handles.
        if (r*10<h*5) {
            if (lo>2 || hi>r+4 || hi*5<r*2-5) reject=true;
            if (r*10>=h*3 && width*4<w) reject=true;
            body++;
        }
        if (r*10>=h*4 && r*10<=h*8 && hi>=w-max(3,w/4) && lo<=2) peak++;
        if (r*10>=h*8) {
            // A deep notch can still touch the leading edge until the
            // final tenth of a tall, outlined arrow.
            if (r*10>=h*9 && (hi*4<w || width*4>w*3)) reject=true;
            if (lo*5>=w-3 && width>=2) stem++;
        }
    }
    int4 parts=simd_sum(int4(peak,stem,fail,body));
    if (simd_any(reject) || !parts.x || parts.y<(h<17?1:2) || parts.z>1 || parts.w*2+2<h) return;
    uint noise=0;
    // A narrow bright rim and a size-limited dark trailing shadow are allowed.
    // Reject extra marks rather than replacing a rectangular region.
    for (int r=first;r<52;r+=stride) {
        ulong nearby=strong[r]|strong[max(0,r-1)]|strong[min(51,r+1)];
        ulong core=nearby|(nearby<<1)|(nearby>>1);
        // A light fill can be closer to the background than the dark
        // outline. It is safe only between the two edges of the same row.
        if (strong[r] && (r-top)*10<=7*h) {
            ulong span=(~0ul<<ctz(strong[r])) & (~0ul>>clz(strong[r]));
            core|=span;
        }
        if ((light[r]&~core)!=0) reject=true;
        ulong tail=nearby|strong[min(51,r+2)];
        int radius=h<23?5:9;
        for(int step=2;step<=radius;step++) tail|=strong[max(0,r-step)];
        ulong contour=core|tail|(tail>>1)|(tail>>2);
        for (int step=1;step<=radius;step++) contour|=tail<<step;
        ulong extra=ink[r]&~contour;
        if (extra) {
            // A handful of faint HEVC residuals can lie just outside
            // the contour. Validate them here for source cleanup only.
            noise+=popcount(extra);
            if (extra&detail[r]) reject=true;
            ulong close=0;
            for (int i=max(0,r-4);i<=min(51,r+4);i++) close|=strong[i];
            if (extra&~expandTwo(expandTwo(close))) reject=true;
            ink[r]&=contour;
        }
    }
    if (simd_any(reject) || simd_sum(noise)>10) return;
    simdgroup_barrier(mem_flags::mem_threadgroup);
    // Count geometric conflicts even when one of them later fails the
    // history check. A rejected second shape still makes the frame unsafe.
    uint key=(ref.x+uint(left))|((ref.y+uint(top))<<13);
    if (row==0) {
        atomic_fetch_min_explicit(&out.minOrigin,key,memory_order_relaxed);
        atomic_fetch_max_explicit(&out.maxOrigin,key,memory_order_relaxed);
    }
    // When acquiring or moving a template, two stationary icons are
    // insufficient: verify that the previous location cleared as well.
    int dx=abs(int(last.x)-int(ref.x)),dy=abs(int(last.y)-int(ref.y));
    bool separated=signature ? (dx>int(last.z)+5 || dy>int(last.w)+5) : (dx>=9 || dy>=9);
    if (last.z && last.w && separated &&
        last.x+14<y.get_width() && last.y+16<y.get_height()) {
        // With overlapping positions the current, fully checked arrow
        // can cover part of the old sample. Require independently visible
        // background in the old patch and keep the veto for any other mark.
        int2 prior=int2(last.xy)-origin;
        bool overlap=all(prior>=0) && all(prior<int2(40,52)) &&
            (ink[prior.y]&(1ul<<prior.x))!=0;
        float earlier=overlap ? bg : y.read(last.xy).r;
        uint marks=0,visible=0;
        for (uint i=row;i<100;i+=uint(stride)) {
            uint x=3+i%10,r=5+i/10;
            int2 q=prior+int2(x,r);
            if (all(q>=0) && all(q<int2(40,52)) && (ink[q.y]&(1ul<<q.x))) continue;
            visible++;
            if (abs(y.read(last.xy+uint2(x,r)).r-earlier)>.20f) marks++;
        }
        if (simd_sum(marks)>=5 || simd_sum(visible)<25) return;
    }
    device ArrowCandidate &a=out.candidates[index];
    for (int i=first;i<52;i+=stride) a.rows[i]=ink[i];
    if (row) return;
    a.x=ref.x;a.y=ref.y;a.width=w;a.height=h;
    uint rank=uint((abs(left-5)+abs(top-5))*32)+index;
    if (signature==0 || abs(w-int(signature&255u))>2 || abs(h-int(signature>>8))>2)
        rank|=1u<<30;
    atomic_fetch_min_explicit(&out.winner,rank,memory_order_relaxed);
}
// One decision per drawable. Only the original decoded planes are read.
// Values 1..3 are the strict arrow, I-beam and cross. 4 is a fitted contour.
struct ArrowReadout {
    uint winner,minOrigin,maxOrigin,reserved;
    ArrowCandidate candidates[32];
};
struct PointerPlan {
    uint x,y,sampleWidth,sampleHeight;
    uint kind,move,index,scale4;
    uint width,height,refX,refY;
    int dx,dy;
    uint imageWidth,imageHeight;
};
inline bool containsPointerPixel(const device ArrowReadout &arrows,PointerPlan p,int2 q) {
    if (any(q<0) || any(q>=int2(p.width,p.height))) return false;
    if (p.kind==4)
        return (arrows.candidates[p.index].rows[q.y]&(1ul<<q.x))!=0;
    return pointerShape((q*4+2)/int(p.scale4),p.kind-1);
}
inline PointerPlan choosePointer(constant int2 *points,const device uint4 &hits,
                                  const device ArrowReadout &arrows,uint4 params,uint2 size) {
    PointerPlan p={};
    if (!params.x || params.x>32 || any(size>8192u)) return p;
    bool contour=params.w!=0 && arrows.minOrigin!=0xffffffffu;
    bool flexible=contour && arrows.winner!=0xffffffffu;
    if (contour && arrows.minOrigin!=arrows.maxOrigin) return p;
    if (flexible && (arrows.winner&31u)>=params.x) return p;
    int2 src,extent,ref;
    if (hits.x!=0xffffffffu) {
        if (hits.z!=hits.w || hits.x>=375u*params.x) return p;
        PointerArea a=pointerArea(points,hits.x);
        if (contour) {
            int2 other=int2(arrows.minOrigin&8191u,(arrows.minOrigin>>13)&8191u);
            if (a.shape!=0 || any(abs(other-a.top)>3)) return p;
        }
        p.kind=a.shape+1;p.index=hits.x/375u;p.scale4=a.scale4;
        src=a.top;extent=a.extent;ref=src-3;
        // The timing probe keeps its original newest match within +/-2 px.
        // Drawing can use an exact hit on that same unique silhouette.
        // This avoids undershooting on dense paths and at reversals.
        int2 tip=src+(a.shape==0 ? int2(0) : extent/2);
        if (any(points[p.index]!=tip)) {
            for (uint i=p.index+1;i<params.x;i++) {
                if (all(points[i]==tip)) { p.index=i;break; }
            }
        }
        p.sampleWidth=extent.x;p.sampleHeight=extent.y;
    } else if (flexible) {
        p.kind=4;p.index=arrows.winner&31u;
        const device ArrowCandidate &a=arrows.candidates[p.index];
        src=int2(a.x,a.y);extent=int2(40,52);ref=src;
        p.sampleWidth=a.width;p.sampleHeight=a.height;
    } else return p; // timing-only hits and motion scores never authorize a draw
    if (any(src<0) || any(ref<0) || any(src+extent>int2(size))) return PointerPlan{};
    p.x=src.x;p.y=src.y;p.width=extent.x;p.height=extent.y;
    p.refX=ref.x;p.refY=ref.y;p.imageWidth=size.x;p.imageHeight=size.y;
    if (params.z!=p.kind || !params.y || !p.index) return p;
    if (p.kind==4) {
        if (arrows.winner>=(1u<<30)) return p;
    } else if ((p.sampleWidth|(p.sampleHeight<<8))!=params.y) return p;
    int2 delta=points[0]-points[p.index];
    int2 dest=src+delta;
    if (all(abs(delta)<=4) || any(dest<1) || any(dest+extent>=int2(size))) return p;
    p.dx=delta.x;p.dy=delta.y;p.move=1;
    return p;
}
// A bounded compression halo can be removed at the source without
// becoming part of the copied silhouette. Evaluate the actual scaled
// arrow rows, not its bounding box. Only used on the strict arrow.
inline bool nearArrow(PointerPlan p,int2 q) {
    int2 lo=(max(q-3,0)*4+2)/int(p.scale4);
    int2 hi=min(((q+3)*4+2)/int(p.scale4),int2(11,18));
    uint span=((2u<<hi.x)-1u)&(~0u<<lo.x);
    for (int i=lo.y;i<=hi.y;i++) if (arrowRows[i]&span) return true;
    return false;
}
// Compression specks are short. A continuous low-contrast stroke can
// be a rule or part of a glyph. Never treat that as an erasable halo.
inline bool faintStroke(texture2d<float,access::read> y,uint2 sample,float bg,float delta) {
    constexpr int2 axes[]={int2(1,0),int2(0,1),int2(1,1),int2(1,-1)};
    int2 size=int2(y.get_width(),y.get_height());
    for (int axis=0;axis<4;axis++) {
        int count=1;
        for (int side=-1;side<=1;side+=2) {
            int2 q=int2(sample);
            for (int i=1;i<=4;i++) {
                q+=axes[axis]*side;
                if (any(q<0) || any(q>=size)) break;
                float d=y.read(uint2(q)).r-bg;
                if (d*delta<=0 || abs(d)<2.5f/255.f || abs(d)>10.5f/255.f) break;
                if (++count==5) return true;
            }
        }
    }
    return false;
}
kernel void planPointer(texture2d<float,access::read> y [[texture(0)]],
                        texture2d<float,access::read> uv [[texture(1)]],
                        constant int2 *points [[buffer(0)]],
                        const device uint4 &hits [[buffer(1)]],
                        const device ArrowReadout &arrows [[buffer(2)]],
                        device PointerPlan &output [[buffer(3)]],
                        constant uint4 &params [[buffer(4)]],
                        constant uint4 &last [[buffer(5)]],
                        uint lane [[thread_index_in_threadgroup]]) {
    uint2 size=uint2(y.get_width(),y.get_height());
    PointerPlan p=choosePointer(points,hits,arrows,params,size);
    threadgroup atomic_uint deny;
    if (lane==0) atomic_store_explicit(&deny,0,memory_order_relaxed);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    // Do not build confidence from two static arrow-like shapes. The
    // fitted contour has its own equivalent source check in findLocalArrow.
    if (p.kind && p.kind!=4 && p.kind==params.z && last.z && last.w &&
        all(last.xy>=3u) && all(last.xy+last.zw<size)) {
        int2 diff=int2(p.x,p.y)-int2(last.xy);
        if (any(abs(diff)>int2(last.zw)+2)) {
            float bg=y.read(last.xy-3u).r;
            for(uint i=lane;i<last.z*last.w;i+=64) {
                uint2 q=last.xy+uint2(i%last.z,i/last.z);
                if (abs(y.read(q).r-bg)>.18f) {
                    atomic_fetch_or_explicit(&deny,2u,memory_order_relaxed);
                    break;
                }
            }
        }
    }
    if (p.move) {
        uint2 ref=uint2(p.refX,p.refY);
        float bg=y.read(ref).r;
        float2 color=uv.read(ref/2).rg;
        int2 shift=int2(p.dx,p.dy);
        // Guard the entire source plus a small rim. A tinted or
        // shadowed outline outside the mask would leave an echo behind.
        int2 origin=int2(p.x,p.y);
        int pad=p.kind==4 ? 0 : p.kind==1 ? 3 : 2;
        uint stride=p.width+2*pad;
        for(uint i=lane;i<stride*(p.height+2*pad);i+=64) {
            int2 q=int2(i%stride,i/stride)-pad;
            if (containsPointerPixel(arrows,p,q)) continue;
            uint2 sample=uint2(origin+q);
            float delta=y.read(sample).r-bg;
            float level=abs(delta);
            float2 tint=abs(uv.read(sample/2).rg-color);
            // The contour probe has already bounded outliers in the
            // fitted case. For a template allow only weak, neutral
            // compression residuals immediately next to its exact mask.
            bool halo=p.kind==1 && level>2.5f/255.f;
            float limit=halo ? 10.5f : (p.kind==4 ? 5.5f : 4.5f);
            if (level>limit/255.f || any(tint>(halo ? 2.5f : 4.5f)/255.f) ||
                (halo && !nearArrow(p,q)) ||
                ((p.kind==1 || p.kind==4) && level>2.5f/255.f && faintStroke(y,sample,bg,delta))) {
                atomic_fetch_or_explicit(&deny,1u,memory_order_relaxed);
                break;
            }
        }
        for (uint i=lane;i<p.width*p.height;i+=64) {
            int2 q=int2(i%p.width,i/p.width);
            // A pre-existing mark or text at the destination earns a
            // complete HDMI fallback. Ignore the overlap with this cursor.
            if (containsPointerPixel(arrows,p,q+shift)) continue;
            uint2 dest=uint2(int2(p.x,p.y)+shift+q);
            if (abs(y.read(dest).r-bg)>5.5f/255.f || any(abs(uv.read(dest/2).rg-color)>5.5f/255.f)) {
                atomic_fetch_or_explicit(&deny,1u,memory_order_relaxed);
                break;
            }
        }
    }
    threadgroup_barrier(mem_flags::mem_threadgroup);
    if (lane==0) {
        uint skipped=atomic_load_explicit(&deny,memory_order_relaxed);
        if (skipped&2) p=PointerPlan{};
        if (skipped) p.move=0;
        output=p;
    }
}
struct MovedRaster { float4 pos [[position]]; float2 pixel; uint copy [[flat]]; uint trim [[flat]]; };
vertex MovedRaster singlePointerQuad(uint id [[vertex_id]],uint copy [[instance_id]],
                                     const device PointerPlan &p [[buffer(0)]],
                                     constant uint &unsharp [[buffer(1)]]) {
    if (!p.move) return {float4(2,2,0,1),float2(0),0,0};
    uint trim=copy ? 0u : unsharp;
    uint pad=(!copy && p.kind==1) ? 3u : trim;
    float2 pixel=float2(id&1,id>>1)*(float2(p.width,p.height)+float(2*pad))-float(pad);
    float2 xy=float2(p.x,p.y)+pixel;
    if (copy) xy+=float2(p.dx,p.dy);
    float2 pos=xy/float2(p.imageWidth,p.imageHeight);
    return {float4(pos*float2(2,-2)+float2(-1,1),0,1),pixel,copy,trim};
}
fragment float4 singlePointerColor(MovedRaster in [[stage_in]],
                                    const device PointerPlan &p [[buffer(0)]],
                                    const device ArrowReadout &arrows [[buffer(1)]],
                                    texture2d<float,access::read> y [[texture(0)]],
                                    texture2d<float,access::read> uv [[texture(1)]]) {
    int2 q=int2(floor(in.pixel));
    bool ink=containsPointerPixel(arrows,p,q);
    // Only the erasing pass sees small outliers validated by the probes.
    // Neither the copied pixels nor the destination footprint grow.
    uint2 source=uint2(int2(p.x,p.y)+q);
    uint2 bg=uint2(p.refX,p.refY);
    bool checked=p.kind==1 || (p.kind==4 && all(q>=0) && all(q<int2(p.width,p.height)));
    bool erase=ink || (!in.copy && checked && abs(y.read(source).r-y.read(bg).r)>2.5f/255.f);
    // The five-tap sharpening pass can leave an outline around an
    // erased cursor. Restore just those four-neighbor samples from
    // the unsharpened frame. Never expand the copied silhouette.
    if (!erase && (!in.trim ||
        !(containsPointerPixel(arrows,p,q+int2(1,0)) ||
          containsPointerPixel(arrows,p,q-int2(1,0)) ||
          containsPointerPixel(arrows,p,q+int2(0,1)) ||
          containsPointerPixel(arrows,p,q-int2(0,1))))) discard_fragment();
    // Keep the writes disjoint for short moves. Both halves sample the
    // same immutable HDMI image, including when the footprints intersect.
    if (!in.copy && containsPointerPixel(arrows,p,q-int2(p.dx,p.dy))) discard_fragment();
    uint2 readAt=(in.copy || !erase) ? source : bg;
    return rgb709(y.read(readAt).r,uv.read(readAt/2).rg);
}

// Prizma: all filtering is on the decoded grid, before Retina scaling.
// The maximum step is six video levels. Ignore quantisation noise and
// prevent ringing outside the local envelope or outside video black/white.
inline float textY(texture2d<float> y,uint2 p,uint options) {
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
inline float edgeWeight(texture2d<float> y,uint2 p,uint2 q) {
    return .25f*(1.f-smoothstep(6.f/255,52.f/255,abs(y.read(p).r-y.read(q).r)));
}
inline uint2 nextUV(texture2d<float> y,uint2 p) {
    return uint2((p.x&1)?min(p.x+1,y.get_width()-1):(p.x?p.x-1:0),
                 (p.y&1)?min(p.y+1,y.get_height()-1):(p.y?p.y-1:0));
}
inline float2 smoothUV(texture2d<float> y,texture2d<float,access::read> uv,uint2 p) {
    uint2 q=nextUV(y,p),h=uint2(q.x,p.y),v=uint2(p.x,q.y);
    float wx=edgeWeight(y,p,h),wy=edgeWeight(y,p,v);
    return mix(mix(uv.read(p/2).rg,uv.read(h/2).rg,wx),
               mix(uv.read(v/2).rg,uv.read(q/2).rg,wx*4.f*edgeWeight(y,p,q)),wy);
}
// Image option bits match Upscale.h. The low byte controls sharpening.
constant uint smoothChromaFlag=256, textColorFlag=1024;

// Estimate local chroma from luma only where the decoded samples support
// a two-colour edge. The nine observations always come from the base UV.
// A validated 422 row supplies only the anchor at p, never a neighbour.
constexpr sampler cellS(coord::pixel,filter::linear,address::clamp_to_edge);
inline float2 pairY(texture2d<float> y,uint2 q,uint lines) {
    // The linear sampler averages the two rows of a 420 sample. Keep the
    // two columns distinct to handle both centred and co-sited chroma.
    float2 left=float2(q.x*2+.5f,(q.y+.5f)*lines);
    return float2(y.sample(cellS,left).r,y.sample(cellS,left+float2(1,0)).r)*255.f;
}
// A repeated two-pixel pattern can be lost entirely at half resolution.
// At its border the background alone can create a spurious correlation.
inline bool repeatsPair(texture2d<float> y,uint2 p,uint2 axis,float first) {
    uint2 other=p^axis;
    float second=y.read(other).r*255.f;
    float contrast=abs(first-second);
    if (contrast<12.f) return false;
    float tol=2.f+contrast*.16f;
    uint2 size=uint2(y.get_width(),y.get_height());
    for (int d=-2;d<=2;d+=4) {
        int2 delta=int2(axis)*d;
        uint2 a=uint2(int2(p)+delta);
        if (any(a>=size)) continue;
        if (abs(y.read(a).r*255.f-first)<tol &&
            abs(y.read(a^axis).r*255.f-second)<tol) return true;
    }
    return false;
}
inline float2 glyphUV(texture2d<float> y,texture2d<float,access::read> uv,
                      uint2 p,float2 anchor,bool rowKnown) {
    bool packed=uv.get_height()==y.get_height();
    uint lines=packed?1:2;
    uint2 q=uint2(p.x/2,p.y/lines);
    int2 hi=int2(uv.get_width(),uv.get_height())-1,lo=0;
    if (packed) {
        // The CPU fallback has already merged the residual. Stay in
        // this tile because there is no independent validity map here.
        lo=int2(q/32)*32;
        hi=min(hi,lo+31);
    }
    float luma=y.read(p).r*255.f;
    float2 centre=pairY(y,q,lines);
    float2 pair=rowKnown ? pairY(y,uint2(q.x,p.y),1) : centre;
    if (all(abs(pair-luma)<.25f)) return anchor;

    if (repeatsPair(y,p,uint2(1,0),luma) ||
        (!rowKnown && repeatsPair(y,p,uint2(0,1),luma))) return anchor;

    // Subtract the centre before accumulating moments in 8-bit units.
    float4 origin=float4(centre,uv.read(q).rg*255.f);
    float4 sum=0, squares=0, products=0;
    float xy=0;
    float2 low=0, high=0;
    for (int j=-1;j<=1;j++) for (int i=-1;i<=1;i++) {
        if (!i && !j) continue;
        uint2 s=uint2(clamp(int2(q)+int2(i,j),lo,hi));
        float4 d=float4(pairY(y,s,lines),uv.read(s).rg*255.f)-origin;
        sum+=d;
        squares+=d*d;
        products+=d.xxyy*d.zwzw;
        xy+=d.x*d.y;
        low=min(low,d.zw);
        high=max(high,d.zw);
    }
    float4 mean=sum/9.f;
    float4 energy=max(squares-sum*mean,0.f);
    products-=sum.xxyy*mean.zwzw;
    xy-=sum.x*mean.y;
    float uvEnergy=energy.z+energy.w;
    float3 var=float3(max(0.f,(energy.x+energy.y+2*xy)*.25f),energy.xy);
    float2 centreCov=(products.xy+products.zw)*.5f;
    float3 explained=float3(dot(centreCov,centreCov),dot(products.xy,products.xy),
                            dot(products.zw,products.zw))/(var+1.f);
    float3 r2=explained/(uvEnergy+1.f);
    // Prefer the average. Change phase only on strong, unambiguous evidence.
    bool left=r2.y>r2.z;
    float2 side=left ? products.xy : products.zw;
    float sideVar=left ? var.y : var.z;
    float sideFit=max(r2.y,r2.z);
    bool shift=sideFit>max(.86f,r2.x+.065f) && max(abs(side.x),abs(side.y))>.10f*sideVar;
    float2 weight=shift ? (left ? float2(1,0) : float2(0,1)) : float2(.5f);
    float spread=shift ? sideVar : var.x;
    float fit=shift ? sideFit : r2.x;
    float2 slope=(shift ? side : centreCov)/(spread+24.f);
    float anchorY=dot(pair,weight);
    float dl=luma-anchorY;
    float2 base=anchor*255.f-origin.zw;
    float2 offset=mean.zw+slope*(anchorY-dot(centre+mean.xy,weight))-base;

    // Avoid smoothing through a hue change or colouring a near-neutral
    // subpixel fringe. A flat cell, weak fit or discordant anchor is skipped.
    float trust=smoothstep(.37f,.73f,fit)*smoothstep(16.f,80.f,spread);
    // Residual energy of nine samples. Thresholds are 9 and 18 RMS codes.
    trust*=1.f-smoothstep(9.f*9*9,18.f*18*9,uvEnergy*(1.f-fit));
    // Opposite slopes on alternating columns make the phase ambiguous.
    float disagreement=-dot(products.xy,products.zw)/sqrt((energy.x+1.f)*(energy.y+1.f))/(uvEnergy+1.f);
    trust*=1.f-smoothstep(.15f,.45f,disagreement);
    float2 pos=origin.zw+high-128.f, neg=128.f-origin.zw-low;
    float2 peak=max(pos,neg), opposed=min(pos,neg);
    trust*=1.f-(1.f-smoothstep(17.f,26.f,max(peak.x,peak.y)))*smoothstep(1.f,4.f,max(opposed.x,opposed.y));
    trust*=smoothstep(0.f,2.f,abs(dl))*(1.f-smoothstep(8.f,24.f,max(abs(offset.x),abs(offset.y))));
    float2 margin=min(high-low,40.f);
    float2 estimate=base+clamp(slope*dl+clamp(offset,-6.f,6.f),-92.f,92.f);
    estimate=clamp(estimate,min(base,low-margin),max(base,high+margin));
    return saturate(anchor+(estimate-base)*(trust/255.f));
}
inline float4 shade420(uint2 p,texture2d<float> y,
                       texture2d<float,access::read> uv,uint opts) {
    // The optional CPU reference supplies packed, full-height 4:2:2.
    if (uv.get_height()==y.get_height()) {
        uint2 q=uint2(nextUV(y,p).x,p.y);
        float2 c=uv.read(uint2(p.x/2,p.y)).rg;
        if (opts&textColorFlag) c=glyphUV(y,uv,p,c,true);
        else if (opts&smoothChromaFlag) c=mix(c,uv.read(uint2(q.x/2,p.y)).rg,edgeWeight(y,p,q));
        return rgb709(textY(y,p,opts),c);
    }
    float2 c=uv.read(p/2).rg;
    if (opts&textColorFlag) c=glyphUV(y,uv,p,c,false);
    else if (opts&smoothChromaFlag) c=smoothUV(y,uv,p);
    return rgb709(textY(y,p,opts),c);
}
fragment float4 text420(Raster v [[stage_in]],texture2d<float> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],constant uint &opts [[buffer(1)]]) {
    return shade420(uint2(v.pos.xy),y,uv,opts);
}
inline float4 shade422(uint2 p,texture2d<float> y,
                       texture2d<float,access::read> uv,texture2d<float,access::read> ay,
                       texture2d<float,access::read> au,const device uchar *valid,
                       uint opts) {
    uint row=(p.y/32)*((uv.get_width()+31)/32);
    if (!valid[row+p.x/64]) return shade420(p,y,uv,opts);
    float2 c=restore422(p,uv,ay,au,valid);
    if (opts&textColorFlag) c=glyphUV(y,uv,p,c,true);
    else if (opts&smoothChromaFlag) {
        uint2 q=uint2(nextUV(y,p).x,p.y);
        if (valid[row+q.x/64]) c=mix(c,restore422(q,uv,ay,au,valid),edgeWeight(y,p,q));
    }
    return rgb709(textY(y,p,opts),c);
}
fragment float4 text422(Raster v [[stage_in]],texture2d<float> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],texture2d<float,access::read> ay [[texture(2)]],
                       texture2d<float,access::read> au [[texture(3)]],const device uchar *valid [[buffer(0)]],
                       constant uint &opts [[buffer(1)]]) {
    return shade422(uint2(v.pos.xy),y,uv,ay,au,valid,opts);
}
inline float4 shade444(uint2 p,texture2d<float> y,
                       texture2d<float,access::read> uv,texture2d<float,access::read> ay,
                       texture2d<float,access::read> au,constant uchar *mask,
                       uint opts) {
    uint tile=(p.y/32)*(ay.get_width()/64)+p.x/64;
    if (!(mask[tile/8]&(1u<<(tile%8)))) return shade420(p,y,uv,opts);
    return rgb709(textY(y,p,opts),restore444(p,uv,ay,au,mask));
}
fragment float4 text444(Raster v [[stage_in]],texture2d<float> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],texture2d<float,access::read> ay [[texture(2)]],
                       texture2d<float,access::read> au [[texture(3)]],constant uchar *mask [[buffer(0)]],
                       constant uint &opts [[buffer(1)]]) {
    return shade444(uint2(v.pos.xy),y,uv,ay,au,mask,opts);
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
inline float4 lensRim(Raster v,constant Lens& lens) {
    float2 d=abs(v.uv-.5)*lens.points-lens.points*.5+13.;
    float edge=length(max(d,float2(0)))+min(max(d.x,d.y),0.f)-13.;
    if (edge>0.) discard_fragment();
    if (edge> -1.5) return float4(.10,.13,.17,1.);
    if (edge> -3.) return float4(.36,.81,1.,1.);
    return float4(0);
}
fragment float4 lensColor(Raster v [[stage_in]],constant Lens& lens [[buffer(2)]],
                          texture2d<float> y [[texture(0)]],texture2d<float> uv [[texture(1)]]) {
    float4 rim=lensRim(v,lens);
    if (rim.a>0) return rim;
    float2 p=lens.sampleBox.xy+v.uv*lens.sampleBox.zw;
    return rgb709(y.sample(linearS,p).r,uv.sample(linearS,p).rg);
}

// Inspect the same source pixel and the same tile mask as the main pass.
// Use nearest source coordinates for colour inspection even with MetalFX.
inline uint2 lensPixel(Raster v,constant Lens& lens,texture2d<float> y) {
    float2 uv=lens.sampleBox.xy+v.uv*lens.sampleBox.zw;
    uint2 size=uint2(y.get_width(),y.get_height());
    return min(uint2(saturate(uv)*float2(size)),size-1);
}
fragment float4 lens420(Raster v [[stage_in]],constant Lens& lens [[buffer(2)]],
                       texture2d<float> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],constant uint &opts [[buffer(1)]]) {
    float4 rim=lensRim(v,lens);
    if (rim.a>0) return rim;
    return shade420(lensPixel(v,lens,y),y,uv,opts);
}
fragment float4 lens422(Raster v [[stage_in]],constant Lens& lens [[buffer(2)]],
                       texture2d<float> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],texture2d<float,access::read> ay [[texture(2)]],
                       texture2d<float,access::read> au [[texture(3)]],const device uchar *valid [[buffer(0)]],
                       constant uint &opts [[buffer(1)]]) {
    float4 rim=lensRim(v,lens);
    if (rim.a>0) return rim;
    return shade422(lensPixel(v,lens,y),y,uv,ay,au,valid,opts);
}
fragment float4 lens444(Raster v [[stage_in]],constant Lens& lens [[buffer(2)]],
                       texture2d<float> y [[texture(0)]],
                       texture2d<float,access::read> uv [[texture(1)]],texture2d<float,access::read> ay [[texture(2)]],
                       texture2d<float,access::read> au [[texture(3)]],constant uchar *mask [[buffer(0)]],
                       constant uint &opts [[buffer(1)]]) {
    float4 rim=lensRim(v,lens);
    if (rim.a>0) return rim;
    return shade444(lensPixel(v,lens,y),y,uv,ay,au,mask,opts);
}
