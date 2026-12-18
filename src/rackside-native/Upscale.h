// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdbool.h>

// Existing Mac profile values 0, 1 and 2 remain stable. Only the final
// drawable changes size. The HEVC stream and HDMI coordinate grid are fixed.
enum { RNFitSource=0, RNRetinaAuto=1, RNPixels1x=2, RNUltraHD=3 };
enum { RNSpatialFlag=512 };
static inline bool RNWantsSpatial(unsigned mode) {
    return mode==RNRetinaAuto || mode==RNUltraHD;
}
static inline CGSize RNOutputSize(CGSize input,CGSize points,CGFloat scale,unsigned mode) {
    if (!RNWantsSpatial(mode) || !isfinite(input.width) || !isfinite(input.height) ||
        input.width<=0 || input.height<=0) return input;
    CGFloat k=fmin(2.,fmin(3840./input.width,2160./input.height));
    if (mode==RNRetinaAuto) {
        if (!isfinite(scale) || scale<=0 || !isfinite(points.width) || !isfinite(points.height))
            return input;
        k=fmin(k,fmin(points.width/input.width,points.height/input.height)*scale);
    }
    if (k<=1.) return input;
    CGSize out=CGSizeMake(round(input.width*k),round(input.height*k));
    return out.width>input.width && out.height>input.height ? out : input;
}
