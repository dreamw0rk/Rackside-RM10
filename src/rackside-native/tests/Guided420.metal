// SPDX-License-Identifier: GPL-3.0-or-later
// Offline comparison. Infer a local UV slope from nine decoded chroma
// samples and their 2x2 luma means. No side picture or motion history.
inline float pixelMean(texture2d<float,access::read> y, uint2 p) {
    return (y.read(p).r+y.read(p+uint2(1,0)).r+
            y.read(p+uint2(0,1)).r+y.read(p+uint2(1,1)).r)*0.25f;
}
fragment float4 guided420(Raster v [[stage_in]], texture2d<float,access::read> y [[texture(0)]],
                          texture2d<float,access::read> uv [[texture(1)]]) {
    uint2 p=uint2(v.pos.xy), q=p/2;
    int2 hi=int2(uv.get_width(),uv.get_height())-1;
    float2 base=uv.read(q).rg, lo=base, top=base;
    float anchor=pixelMean(y,q*2), l=y.read(p).r;
    float var=0;
    float2 cov=0;
    for(int j=-1;j<=1;j++) for(int i=-1;i<=1;i++) {
        uint2 s=uint2(clamp(int2(q)+int2(i,j),int2(0),hi));
        float2 c=uv.read(s).rg;
        float dl=pixelMean(y,s*2)-anchor;
        cov+=dl*(c-base);
        var+=dl*dl;
        lo=min(lo,c);
        top=max(top,c);
    }
    float2 color=clamp(base+cov*((l-anchor)/(var+0.01f)),lo,top);
    return rgb709(l,color);
}
