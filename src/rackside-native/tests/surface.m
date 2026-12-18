// SPDX-License-Identifier: GPL-3.0-or-later
#import "Surface.h"
#import "StreamSettings.h"
#include <assert.h>
int main(void) {
    @autoreleasepool {
        NSRect pieces[4],frame=NSMakeRect(2,3,190,100);
        for (int y=-35;y<140;y+=12) for(int x=-20;x<230;x+=17) {
            NSRect hud=NSMakeRect(x,y,65,30),cut=NSIntersectionRect(frame,hud);
            unsigned n=RNCursorRects(frame,hud,pieces);
            CGFloat area=NSWidth(cut)*NSHeight(cut);
            for(unsigned i=0;i<n;i++){
                assert(NSContainsRect(frame,pieces[i]) && !NSIntersectsRect(hud,pieces[i]));
                for(unsigned j=0;j<i;j++) assert(!NSIntersectsRect(pieces[i],pieces[j]));
                area+=NSWidth(pieces[i])*NSHeight(pieces[i]);
            }
            assert(area==NSWidth(frame)*NSHeight(frame));
        }
        assert(!RNCursorRects(frame,frame,pieces));
        puts("Cursor exclusion, overlay edges and coverage OK");
        NSRect screens[]={{ {0,0},{1440,900}},{{0,0},{1920,1080}},{{-5,12},{1792,1164}},{{0,0},{900,1200}}};
        for (size_t k=0;k<4;k++) {
            for (NSString *mode in RNResolutions()) {
                CGSize size=RNSize(mode);
                for (int scale=1;scale<=2;scale++) {
                    NSRect rect=RNNativePixels(screens[k],size,scale);
                    if (NSIsEmptyRect(rect))
                        assert(NSWidth(screens[k])*scale<size.width || NSHeight(screens[k])*scale<size.height);
                    else {
                        assert(NSContainsRect(screens[k],rect));
                        assert(NSWidth(rect)*scale==size.width && NSHeight(rect)*scale==size.height);
                        assert(round(rect.origin.x*scale)==rect.origin.x*scale);
                        int px,py;
                        assert(RNMouseInFrame(NSMakePoint(NSMidX(rect),NSMidY(rect)),rect,size,&px,&py));
                        assert(px==size.width/2 && py==size.height/2);
                    }
                    CGSize target=RNRetinaSize(screens[k],size,scale);
                    assert(target.width>=size.width && target.height>=size.height);
                    assert(target.width<=size.width*2 && target.height<=size.height*2);
                }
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
