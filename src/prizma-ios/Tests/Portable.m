// SPDX-License-Identifier: GPL-3.0-or-later
#import "MobileProfile.h"
#import "InputState.h"
#import "StreamSettings.h"
#import "SessionPolicy.h"
#import "BoardControl.h"
#include <assert.h>
#include "Touch.inc"
#include "Connections.inc"
static PRNode *parse(NSString *xml) {
    return [PRNode parse:[xml dataUsingEncoding:NSUTF8StringEncoding]];
}
int main(void) {
    @autoreleasepool {
        checkConnections();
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
        assert(PRDelta(&state.scrollX,0.5)==0);
        assert(PRDelta(&state.scrollX,0.5)==1);
        assert(PRDelta(&state.scrollX,-1.5)==-1);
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
        NSDictionary *video=@{@"resolution":@"2304x1440",@"adaptive":@1,@"cap":@0,@"boost":@9,@"aux":@20,@"idle":@150,@"repeat":@5000,@"wait":@0};
        NSDictionary *status=@{@"video":video,@"signal":@"2304x1440",@"requested":@"dvbm",@"ready":@"dvbm",
                               @"session":@NO,@"busy":@NO,@"videoFallback":@NO,@"running":@YES};
        assert(PRBoardValidProfile(video));
        assert(PRBoardValidStatus(status));
        assert(!PRBoardValidStatus(@{@"video":video}));
        assert([[PRBoardVideoAction(video,@"1920x1080",YES) description] isEqual:@"video.1920x1080.1.0.9.20.150.5000.0"]);
        assert(!PRBoardVideoAction(video,@"3440x1440",YES));
        assert([[PRBoardVideoAction(video,@"3440x1440",NO) description] isEqual:@"video.3440x1440.0.0.9.20.150.5000.0"]);
        assert(!PRBoardVideoAction(video,@"9999x1",NO));
        assert(!PRBoardVideoAction(@{@"resolution":@"2304x1440",@"adaptive":@1,@"cap":@99,@"boost":@9,@"aux":@20,@"idle":@150,@"repeat":@5000,@"wait":@0},@"1920x1080",NO));
        assert([PRBoardSummary(status) containsString:@"DVBM"]);
        assert([PRBoardSummary(status) containsString:@"Adaptive 4:2:2"]);
        assert(PRBoardConfirmed(status,status,@"2304x1440",YES));
        assert(!PRBoardConfirmed(status,status,@"2304x1440",NO));
        assert(!PRBoardConfirmed(status,status,@"1920x1080",YES));
        assert(!PRBoardConfirmed(status,nil,@"2304x1440",YES));
        for (NSString *field in @[@"busy",@"session",@"videoFallback",@"running"]) {
            NSMutableDictionary *d=status.mutableCopy;
            d[field]=@(![d[field] boolValue]);
            assert(!PRBoardConfirmed(status,d,@"2304x1440",YES));
        }
        NSMutableDictionary *reply=status.mutableCopy, *saved=video.mutableCopy;
        reply[@"signal"]=@"";
        assert(!PRBoardConfirmed(status,reply,@"2304x1440",YES));
        assert(![PRBoardSummary(reply) containsString:@"2304"]);
        reply[@"signal"]=@"1920x1080";
        assert(!PRBoardConfirmed(status,reply,@"1920x1080",YES));
        saved[@"resolution"]=reply[@"signal"];
        reply[@"video"]=saved;
        assert(PRBoardConfirmed(status,reply,@"1920x1080",YES));
        saved[@"boost"]=@6;
        assert(!PRBoardConfirmed(status,reply,@"1920x1080",YES));
        saved[@"boost"]=@9;
        reply[@"ready"]=@"normal";
        assert(!PRBoardConfirmed(status,reply,@"1920x1080",YES));
        saved[@"adaptive"]=@0;
        assert(PRBoardConfirmed(status,reply,@"1920x1080",NO));
        reply[@"requested"]=@"normal";
        assert(!PRBoardConfirmed(status,reply,@"1920x1080",NO));
        [reply removeObjectForKey:@"ready"];
        assert(!PRBoardValidStatus(reply));
        NSMutableDictionary *rgb=status.mutableCopy; rgb[@"ready"]=@"rgb444"; rgb[@"signal"]=@"1920x1080";
        assert([PRBoardSummary(rgb) containsString:@"RGB 4:4:4"]);
        assert(PRBoardRGBConfirmed(status,rgb,@"1920x1080"));
        assert(!PRBoardRGBConfirmed(status,rgb,@"2304x1440"));
        rgb[@"signal"]=@"2304x1440";
        assert(PRBoardRGBConfirmed(status,rgb,@"2304x1440"));
        assert(!PRBoardConfirmed(status,rgb,@"2304x1440",YES));
        rgb[@"busy"]=@YES;
        assert(!PRBoardRGBConfirmed(status,rgb,@"2304x1440"));
        rgb[@"busy"]=@NO; rgb[@"video"]=saved;
        assert(!PRBoardRGBConfirmed(status,rgb,@"2304x1440"));
        assert([PRBoardErrorMessage(404,nil,NO) containsString:@"inband-control"]);
        assert([PRBoardErrorMessage(409,@"Close web KVM and wait for HDMI capture to stop.",NO) containsString:@"веб-KVM"]);
        assert([PRBoardErrorMessage(500,nil,YES) containsString:@"RGB 4:4:4"]);
        assert([PRBoardErrorMessage(0,nil,NO) containsString:@"не ответил"]);
        assert(RNMbps(150)==150 && RNMbps(120)==120 && RNDisplayFPS(120)==120);
        assert(RNWireFPSFor(CGSizeMake(1920,1080),120)==120);
        puts("Offline probe, release, monitor route, XML bounds, color selection, board control, session ownership and frame gate OK");
    }
}
