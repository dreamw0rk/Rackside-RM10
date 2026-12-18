// SPDX-License-Identifier: GPL-3.0-or-later
// Test source tags and a managed round trip independent of display settings.
#import <Cocoa/Cocoa.h>
#import "../DisplayColor.h"
#include <assert.h>
static void verify(CGColorSpaceRef src,CGColorSpaceRef dst,BOOL wide) {
    assert(src && dst);
    double max=0;
    for(int r=1;r<=3;++r) for(int g=1;g<=3;++g) for(int b=1;b<=3;++b) {
        CGFloat rgb[]={r*.25,g*.25,b*.25,1};
        CGColorRef c=CGColorCreate(src,rgb);
        CGColorRef mapped=CGColorCreateCopyByMatchingToColorSpace(dst,kCGRenderingIntentRelativeColorimetric,c,NULL);
        assert(mapped && CGColorGetNumberOfComponents(mapped)==4);
        if (wide && r==3 && g==1 && b==1) {
            const CGFloat *m=CGColorGetComponents(mapped);
            assert(m[0]<.74 && m[1]>.26);
        }
        CGColorRef restored=CGColorCreateCopyByMatchingToColorSpace(src,kCGRenderingIntentRelativeColorimetric,mapped,NULL);
        assert(restored && CGColorGetNumberOfComponents(restored)==4);
        for(int j=0;j<3;j++) max=fmax(max,fabs(CGColorGetComponents(restored)[j]-rgb[j]));
        CGColorRelease(restored); CGColorRelease(mapped); CGColorRelease(c);
    }
    printf("27 RGB samples, max round-trip error %.6f (normalized)\n",max);
    assert(max<.01);
}
int main(void) {
    @autoreleasepool {
        CAMetalLayer *surface=[CAMetalLayer layer];
        assert(RNValidSourceColor(-1)==RNDesktopSDR && RNValidSourceColor(999)==RNDesktopSDR);
        RNApplySourceColor(surface,RNDesktopSDR);
        assert(surface.colorspace && CFEqual(CGColorSpaceGetName(surface.colorspace),kCGColorSpaceSRGB));
        CGColorSpaceRef p3=CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
        verify(surface.colorspace,p3,YES);
        CGColorSpaceRef display=CGDisplayCopyColorSpace(CGMainDisplayID());
        if(display && CGColorSpaceGetModel(display)==kCGColorSpaceModelRGB) {
            verify(surface.colorspace,display,NO);
        }
        if(display) CGColorSpaceRelease(display);
        RNApplySourceColor(surface,RNVideoSDR);
        assert(surface.colorspace && CFEqual(CGColorSpaceGetName(surface.colorspace),kCGColorSpaceITUR_709));
        verify(surface.colorspace,p3,NO);
        CGColorSpaceRelease(p3);
        RNApplySourceColor(surface,RNUnmanaged);
        assert(!surface.colorspace);
        puts("sRGB, Rec. 709, untagged and ColorSync transforms OK");
    }
}
