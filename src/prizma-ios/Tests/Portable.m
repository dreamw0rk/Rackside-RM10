// SPDX-License-Identifier: GPL-3.0-or-later
#import "MobileProfile.h"
#import "InputState.h"
#import "StreamSettings.h"
#import "SessionPolicy.h"
#include <assert.h>
#include "Touch.inc"
static PRNode *parse(NSString *xml) {
    return [PRNode parse:[xml dataUsingEncoding:NSUTF8StringEncoding]];
}
int main(void) {
    @autoreleasepool {
        checkKeyboard(); checkDesktop(); checkTargets();
        PRInputState state={0};
        assert(!PRTransition(state.keys,256,256,true));
        assert(!PRTransition(state.keys,256,0,true));
        assert(PRTransition(state.keys,256,0xa1,true));
        assert(!PRTransition(state.keys,256,0xa1,true));
        assert(PRTransition(state.keys,256,0xa3,true));
        assert(PRModifiers(&state)==3);
        assert(PRTransition(state.keys,256,0xa1,false));
        assert(PRModifiers(&state)==2);
        assert(PRTransition(state.keys,256,0xa3,false));
        assert(PRModifiers(&state)==0);
        assert(PRTransition(state.buttons,6,1,true));
        assert(PRTransition(state.buttons,6,1,false));
        assert(!PRTransition(state.buttons,6,1,false));
        assert(PRDelta(&state.x,.25)==0);
        assert(PRDelta(&state.x,.75)==1);
        assert(PRDelta(&state.x,-1.5)==-1);
        assert(PRDelta(&state.x,NAN)==0);
        assert(PRDelta(&state.x,-.5)==-1);
        PRNode *root=parse(@"<root status_code=\"200\"><App><ID>1</ID></App><App><AppTitle>RM10 HDMI</AppTitle><ID>9</ID></App></root>");
        assert([[root attributeForName:@"status_code"].stringValue isEqual:@"200"]);
        assert([root elementsForName:@"App"].count==2);
        PRNode *app=[root elementsForName:@"App"].lastObject;
        assert([[app elementsForName:@"AppTitle"].firstObject.stringValue isEqual:@"RM10 HDMI"]);
        assert([app elementsForName:@"ID"].firstObject.stringValue.intValue==9);
        assert(!parse(@"<root><App></root>"));
        assert(!parse(@"<!DOCTYPE root><root/>"));
        assert(!parse([@"<root>" stringByPaddingToLength:70000 withString:@"a" startingAtIndex:0]));
        assert(!parse([@"<x>" stringByPaddingToLength:60 withString:@"<x>" startingAtIndex:0]));
        assert([parse(@"<root><msg>A&amp;B</msg></root>") elementsForName:@"msg"].firstObject.stringValue.length==3);
        for (NSString *mode in RNResolutions()) {
            CGSize size=RNSize(mode);
            assert(RNKnownSize(size.width,size.height));
        }
        assert(RNChromaForSize(RNSize(@"2304x1440"),RNChromaAuto)==RNAdaptive422);
        for (NSString *mode in RNResolutions())
            assert(RNChromaForSize(RNSize(mode),RNChromaAuto)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"1920x1080"),RNAdaptive444)==RNAdaptive444);
        assert(!PRUseMonitor(false,false) && !PRUseMonitor(false,true));
        assert(PRUseMonitor(true,false) && !PRUseMonitor(true,true));
        assert(!RNCanClose(true,false,false,22) && !RNCanClose(true,true,true,0));
        assert(!RNCanClose(true,true,false,28) && RNCanClose(true,true,false,0));
        PRProbe d={.x=.5,.y=.5};
        assert(!PRInspect(NULL,PRMove,1,2,0));
        assert(PRInspect(&d,PRMove,-2048,5000,0) && d.x==0 && d.y==1);
        assert(PRInspect(&d,PRButton,3,1,0) && PRInspect(&d,PRButton,3,0,0) && d.clicks[3]==1);
        assert(PRInspect(&d,PRKey,0,1,3) && d.keys==1 && d.modifiers==3);
        assert(PRInspect(&d,PRKey,0,0,0) && d.keys==1 && d.modifiers==0);
        assert(PRInspect(&d,PRWheel,10,0,0) && d.scrolls==1);
        for(unsigned fps=15;fps<=60;fps+=5){
            RNDisplayGate g={0};unsigned count=0;
            for(unsigned n=1;n<=40;n++) count+=RNRenderUltra(&g,fps,n);
            assert(count==MIN(40,RNDisplayFPS(fps)));
        }
        for (unsigned fps=15;fps<=60;fps+=5) {
            RNDisplayGate g={0}; unsigned count=0;
            for (unsigned n=1;n<=60;n++) count+=RNShouldRender(&g,fps,n);
            assert(count==RNDisplayFPS(fps));
        }
        puts("Offline probe, release, monitor route, XML bounds, color selection, session ownership and frame gate OK");
    }
}
