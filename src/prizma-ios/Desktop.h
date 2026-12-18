// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdbool.h>

// Work entirely in the local safe area. The key deck and session controls
// never cover the trackpad, even in a short landscape window.
typedef struct { CGRect pad,bar,keys; } PRWorkspace;
static inline PRWorkspace PRWorkspaceFor(CGRect safe,bool typing) {
    CGFloat w=safe.size.width,h=safe.size.height,x=safe.origin.x,y=safe.origin.y;
    CGRect keys=CGRectZero;
    if (typing && w>=568 && w>h*1.2) {
        CGFloat kw=fmin(488,fmax(320,round(w*.46))), kh=fmin(288,h);
        keys=CGRectMake(x+w-kw,y+floor((h-kh)/2),kw,kh);
        w-=kw+8;
    } else if (typing) {
        CGFloat kw=fmin(600,w),kh=fmin(fmin(280,fmax(224,round(h*.32))),floor(h*.55));
        keys=CGRectMake(x+floor((w-kw)/2),y+h-kh,kw,kh);
        h-=kh+4;
    }
    CGFloat bw=fmin(w,540), bh=h<280?46:68;
    return (PRWorkspace){
        CGRectMake(x,y,w,fmax(0,h-bh-4)),
        CGRectMake(x+floor((w-bw)/2),y+h-bh,bw,bh),keys
    };
}

// Centre in source coordinates, independent of keyboard and orientation.
typedef struct { CGFloat scale; CGPoint centre; } PRViewport;
static inline PRViewport PRFit(void) { return (PRViewport){1,{.5,.5}}; }
static inline CGFloat PRBound(CGFloat x,CGFloat lo,CGFloat hi) {
    return fmin(hi,fmax(lo,x));
}
static inline CGSize PRFitSize(CGSize area,CGSize pixels) {
    if (pixels.width<=0 || pixels.height<=0) return area;
    CGFloat f=fmin(area.width/pixels.width,area.height/pixels.height);
    return CGSizeMake(f*pixels.width,f*pixels.height);
}
static inline CGFloat PRAxis(CGFloat offset,CGFloat area,CGFloat size) {
    return size<=area?(area-size)*.5:PRBound(offset,area-size,0);
}
static inline CGRect PRFrame(PRViewport v,CGSize area,CGSize pixels) {
    CGSize base=PRFitSize(area,pixels);
    CGFloat w=base.width*v.scale,h=base.height*v.scale;
    return CGRectMake(PRAxis(area.width*.5-v.centre.x*w,area.width,w),
                      PRAxis(area.height*.5-v.centre.y*h,area.height,h),w,h);
}
static inline PRViewport PRTransform(PRViewport start,CGSize area,CGSize pixels,
                                     CGPoint anchor,CGPoint position,CGFloat factor) {
    CGRect old=PRFrame(start,area,pixels);
    if (CGRectIsEmpty(old) || !isfinite(factor) || factor<=0) return start;
    CGFloat z=PRBound(start.scale*factor,1,6);
    if (z<=1.001) return PRFit();
    CGFloat w=old.size.width*z/start.scale,h=old.size.height*z/start.scale;
    // If a pinch begins in the letterbox, anchor it at the nearest video edge.
    CGFloat u=PRBound((anchor.x-old.origin.x)/old.size.width,0,1);
    CGFloat v=PRBound((anchor.y-old.origin.y)/old.size.height,0,1);
    CGFloat x=PRAxis(position.x-u*w,area.width,w);
    CGFloat y=PRAxis(position.y-v*h,area.height,h);
    return (PRViewport){z,{(area.width*.5-x)/w,(area.height*.5-y)/h}};
}

typedef enum { PRPending, PRZoom, PRWheelDrag, PRPanLocal } PRPairAction;
// Lock the intent until lift. A pinch can never inject a wheel tick, even
// when the user pinches back to 1x. Small movements remain a right tap.
static inline PRPairAction PRClassify(CGFloat startSpan,CGFloat span,CGPoint delta,bool zoomed) {
    CGFloat radial=fabs(span-startSpan),travel=hypot(delta.x,delta.y);
    if (radial>=6 && radial>travel*.8) return PRZoom;
    if (travel>=8) return zoomed?PRPanLocal:PRWheelDrag;
    return PRPending;
}

// The HDMI image, not the MetalFX texture or the screen, is Moonlight's
// coordinate space. Input points and the viewport both use pad-local UIKit
// coordinates (origin at top left). Ignore letterboxing except mid-drag.
typedef struct { short x,y,width,height; } PRPointerTarget;
static inline PRPointerTarget PRMapPoint(PRViewport view,CGSize area,CGSize pixels,
                                         CGPoint p,bool dragging) {
    if (!isfinite(p.x) || !isfinite(p.y) || !isfinite(pixels.width) || !isfinite(pixels.height) ||
        pixels.width<2 || pixels.width>32767 || pixels.height<2 || pixels.height>32767 ||
        area.width<=0 || area.height<=0) return (PRPointerTarget){0};
    CGRect image=PRFrame(view,area,pixels);
    if (CGRectIsEmpty(image)) return (PRPointerTarget){0};
    if (!dragging && (!CGRectContainsPoint((CGRect){CGPointZero,area},p) ||
                      !CGRectContainsPoint(image,p))) return (PRPointerTarget){0};
    CGFloat x=(p.x-image.origin.x)*pixels.width/image.size.width;
    CGFloat y=(p.y-image.origin.y)*pixels.height/image.size.height;
    return (PRPointerTarget){(short)PRBound(x,0,pixels.width-1),(short)PRBound(y,0,pixels.height-1),
                             (short)pixels.width,(short)pixels.height};
}
