// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

// Existing Mac profile values 0, 1 and 2 remain stable. Only the final
// drawable changes size. The HEVC stream and HDMI coordinate grid are fixed.
enum { RNFitSource=0, RNRetinaAuto=1, RNPixels1x=2, RNUltraHD=3 };
// Low eight bits are the sharpening percentage. Spatial scaling has its
// own pass. Only the remaining flags select a fixed-grid fragment shader.
enum {
    RNSmoothChromaFlag=256, RNSpatialFlag=512, RNTextColorFlag=1024, RNFastMotionFlag=2048,
    RNImageEffectMask=255|RNSmoothChromaFlag|RNTextColorFlag
};
// One deadline, extended by real wheel or drag input. Do not arm it
// for hover, keyboard input, native-size output or a disabled profile.
static inline bool RNFastMotion(unsigned flags,uint64_t last,uint64_t now) {
    unsigned required=RNFastMotionFlag|RNSpatialFlag;
    return (flags&required)==required && last && now>=last && now-last<220000;
}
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
