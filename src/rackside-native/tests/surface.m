// SPDX-License-Identifier: GPL-3.0-or-later
#import "Surface.h"
#import "StreamSettings.h"
#include <assert.h>
int main(void) {
    @autoreleasepool {
        NSRect screens[]={{ {0,0},{1440,900}},{{0,0},{1920,1080}},{{-5,12},{1792,1164}},{{0,0},{900,1200}}};
        for (size_t k=0;k<4;k++) {
            for (NSString *mode in RNResolutions()) {
                CGSize size=RNSize(mode);
                NSRect region=RNFitRect(screens[k],size);
                int u,v;
                assert(RNMouseInFrame(NSMakePoint(NSMinX(region),NSMaxY(region)-.001),region,size,&u,&v) && !u && !v);
                assert(RNMouseInFrame(NSMakePoint(NSMaxX(region)-.001,NSMinY(region)),region,size,&u,&v));
                assert(u==size.width-1 && v==size.height-1);
                assert(!RNMouseInFrame(NSMakePoint(NSMaxX(region),NSMidY(region)),region,size,&u,&v));
            }
            NSRect r=RNImageRect(screens[k]);
            assert(fabs(NSWidth(r)/NSHeight(r)-1.6)<1e-6);
            int x,y;
            assert(RNMousePoint(NSMakePoint(NSMidX(r),NSMidY(r)),r,&x,&y) && x==1152 && y==720);
            assert(RNMousePoint(NSMakePoint(NSMinX(r),NSMaxY(r)-.001),r,&x,&y) && x==0 && y==0);
            assert(RNMousePoint(NSMakePoint(NSMaxX(r)-.001,NSMinY(r)),r,&x,&y) && x==2303 && y==1439);
            assert(!RNMousePoint(NSMakePoint(NSMidX(r),NSMinY(r)-.001),r,&x,&y));
            assert(!RNMousePoint(NSMakePoint(NSMaxX(r),NSMidY(r)),r,&x,&y));
        }
        int x,y;
        assert(!RNMousePoint(NSZeroPoint,NSZeroRect,&x,&y));
        // Exercise reparenting without ordering the test window on screen.
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
        NSWindow *w=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,960,600)
          styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskResizable
          backing:NSBackingStoreBuffered defer:NO];
        NSView *root=w.contentView;
        NSView *video=[[NSView alloc] initWithFrame:root.bounds];
        CAMetalLayer *metal=[CAMetalLayer layer];
        video.layer=metal;
        video.wantsLayer=YES;
        NSView *home=[NSView new];
        [root addSubview:video];
        [root addSubview:home];
        for (int i=0;i<12;i++) {
            RNInstallSurface(w,video);
            assert(w.contentView==video && video.layer==metal && metal.isOpaque && w.isOpaque);
            assert(CGSizeEqualToSize(metal.drawableSize,CGSizeMake(2304,1440)));
            assert(NSEqualSizes(video.bounds.size,root.bounds.size));
            w.contentView=root;
            video.autoresizingMask=NSViewNotSizable;
            video.layer.backgroundColor=NULL;
            [root addSubview:video positioned:NSWindowBelow relativeTo:home];
            assert(w.contentView==root && video.window==w && video.layer==metal);
            assert(!w.isVisible);
        }
        puts("aspect fit, input edges, hosted surface and 12 window restore cycles OK");
    }
}
