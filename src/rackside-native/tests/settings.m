// SPDX-License-Identifier: GPL-3.0-or-later
#import "HDMI.h"
#include <assert.h>
atomic_bool stopping;
@interface RNBoard (TestState)
@property(nonatomic) BOOL captureHeld;
@end
@interface Fixture : RNBoard
@property(nonatomic) NSArray *responses;
@property(nonatomic) NSMutableArray *actions;
@end
@implementation Fixture
- (NSDictionary *)request:(NSString *)action {
    NSUInteger index=_actions.count;
    [_actions addObject:action];
    assert(index<_responses.count);
    if ([_responses[index] isEqual:@"capture"]) {
        self.captureHeld=YES;
        return nil;
    }
    if ([_responses[index] isEqual:@"unknown"]) return nil;
    return _responses[index];
}
@end
static NSDictionary *state(NSString *size,BOOL busy,BOOL viewer) {
    return @{@"signal":size, @"requested":@"dvbm", @"running":@YES,
        @"busy":@(busy), @"session":@(viewer), @"videoFallback":@NO,
        @"video":@{@"resolution":size, @"adaptive":@(RNCanColor(RNSize(size))),
                    @"cap":@40,@"boost":@3,@"aux":@20,@"idle":@340,@"repeat":@1900,@"wait":@220}};
}
static Fixture *fixture(NSArray *responses) {
    Fixture *board=[[Fixture alloc] initWithHost:@"192.168.1.36"];
    board.actions=[NSMutableArray new];
    board.responses=responses;
    return board;
}
int main(void) {
    @autoreleasepool {
        NSMutableDictionary *restored=[state(@"2304x1440",NO,NO) mutableCopy];
        restored[@"ready"]=@"dvbm";
        Fixture *guard=fixture(@[restored,@"unknown",state(@"2304x1440",NO,YES)]);
        assert([guard dvbmReady] && ![guard dvbmReady] && ![guard dvbmReady]);
        for(NSString *a in guard.actions) assert([a isEqual:@"status"]);
        assert(![[RNBoard alloc] initWithHost:@"192.168.1.36 -o Foo"]);
        assert([RNResolution(@"1920x1080 ") isEqual:@"auto"] && [RNResolution(nil) isEqual:@"auto"]);
        assert([RNMatchDisplay(CGSizeZero) isEqual:@"auto"]);
        assert([RNMatchDisplay(CGSizeMake(1080,1920)) isEqual:@"auto"]);
        assert([RNMatchDisplay(CGSizeMake(3024,1890)) isEqual:@"2304x1440"]);
        assert([RNMatchDisplay(CGSizeMake(3840,2160)) isEqual:@"2560x1440"]);
        for (NSString *name in RNResolutions()) {
            assert([RNMatchDisplay(RNSize(name)) isEqual:name]);
            assert(RNChromaForSize(RNSize(name),RNAdaptive422)==RNAdaptive422);
            CGSize size=RNSize(name);
            assert(RNKnownSize(size.width,size.height));
            assert(RNCanColor(size)==[name isEqual:@"2304x1440"]);
        }
        assert(!RNKnownSize(2560,1200) && RNMbps(-1)==60 && RNMbps(10)==10 && RNMbps(75)==60);
        assert(RNChromaForSize(RNSize(@"1920x1080"),RNChromaAuto)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"1920x1080"),RNAdaptive422)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"2304x1440"),RNAdaptive444)==RNBase);
        assert(RNChromaForSize(RNSize(@"2304x1440"),RNChromaAuto)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"1920x1200"),RNChromaAuto)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"2560x1440"),RNChromaAuto)==RNAdaptive422);
        RNDisplayGate gate={0};
        for (NSNumber *n in @[@60,@30,@15,@20,@60]) {
            unsigned renders=0;
            for (unsigned i=0;i<600;i++) renders+=RNShouldRender(&gate,n.intValue,UINT_MAX-65+i);
            assert(renders==n.intValue*10);
        }
        for (NSNumber *n in @[@60,@30,@15,@20,@60]) {
            unsigned renders=0;
            for (unsigned i=0;i<400;i++) renders+=RNRenderUltra(&gate,n.intValue,UINT_MAX-65+i);
            assert(renders==MIN(n.intValue,40)*10);
        }
        assert([RNMatchDisplay(CGSizeMake(3440,1440)) isEqual:@"3440x1440"]);
        NSString *wide=@"2304x1440", *hd=@"1920x1080";
        NSDictionary *a=state(wide,NO,NO),*b=state(hd,NO,NO),*busy=state(wide,YES,NO),*session=state(wide,NO,YES);
        RNConfirmHDMI yes=^BOOL(NSString *from,NSString *to,BOOL color) {
            assert(![from isEqual:to]);
            assert(color==[to isEqual:wide]);
            return YES;
        };
        Fixture *x=fixture(@[]);
        assert([x prepare:@"auto" color:YES confirm:nil] && !x.actions.count);
        assert(![x prepare:@"invalid" color:NO confirm:nil] && !x.actions.count);
        x=fixture(@[a]);
        assert([x prepare:wide color:YES confirm:nil] && x.actions.count==1);
        x=fixture(@[a]);
        assert(![x prepare:hd color:NO confirm:nil] && x.actions.count==1);
        for (NSArray *states in @[@[busy],@[session],@[a,session],@[a,busy],@[a,b]]) {
            x=fixture(states);
            assert(![x prepare:hd color:YES confirm:yes]);
            for (NSString *action in x.actions) assert([action isEqual:@"status"]);
        }
        NSString *ultra=@"3440x1440";
        x=fixture(@[a]);
        assert(![x prepare:ultra color:YES confirm:yes] && x.actions.count==1);
        NSMutableDictionary *modern=a.mutableCopy;
        modern[@"hdmiModes"]=RNResolutions();
        modern[@"dvbmModes"]=@[hd, wide, @"1920x1200", @"2560x1440"];
        x=fixture(@[modern,modern,state(ultra,NO,NO)]);
        assert([x prepare:ultra color:YES confirm:yes]);
        assert([x.actions.lastObject isEqual:@"video.3440x1440.0.40.3.20.340.1900.220"]);
        x=fixture(@[a,a,b]);
        assert([x prepare:hd color:YES confirm:yes]);
        assert([x.actions.lastObject isEqual:@"video.1920x1080.0.40.3.20.340.1900.220"]);
        x=fixture(@[b,b,a]);
        assert([x prepare:wide color:YES confirm:yes]);
        assert([x.actions.lastObject isEqual:@"video.2304x1440.1.40.3.20.340.1900.220"]);
        x=fixture(@[a,a,@"capture",a,b]);
        assert([x prepare:hd color:YES confirm:yes] && x.actions.count==5 && !x.problem);
        x=fixture(@[a,a,@"capture",session]);
        assert(![x prepare:hd color:YES confirm:yes] && x.actions.count==4);
        x=fixture(@[a,a,@"unknown"]);
        assert(![x prepare:hd color:YES confirm:yes] && x.actions.count==3);
        x=fixture(@[a,a,a]);
        assert(![x prepare:hd color:YES confirm:yes]);
        NSMutableDictionary *active=a.mutableCopy;
        active[@"ready"]=@"dvbm";
        NSMutableDictionary *rgb=active.mutableCopy;
        rgb[@"signal"]=hd;
        rgb[@"ready"]=@"rgb444";
        x=fixture(@[active,@{},rgb]);
        assert([x beginRGB] && x.actions.count==3 && [x.actions[1] isEqual:@"start444"]);
        NSMutableDictionary *wideRGB=rgb.mutableCopy;
        wideRGB[@"signal"]=wide;
        x=fixture(@[active,@{},wideRGB]);
        assert([x beginRGBWide:YES] && [x.actions[1] isEqual:@"start444wide"]);
        x=fixture(@[active,@{},active]);
        assert(![x beginRGBWide:YES]); // A normal 1440p signal is not sufficient
        x=fixture(@[active,@{},rgb]);
        assert(![x beginRGBWide:YES]);
        x=fixture(@[active,@{},b]);  // Persistent 1080p is not transient RGB.
        assert(![x beginRGB]);
        x=fixture(@[b]);
        assert(![x beginRGB] && x.actions.count==1);
        x=fixture(@[active,@"unknown"]);
        assert(![x beginRGB] && x.actions.count==2);
        x=fixture(@[active]);
        assert([x waitForDVBM] && x.actions.count==1);
        atomic_store(&stopping,true);
        x=fixture(@[active]);
        assert(![x beginRGB] && x.actions.count==1);
        x=fixture(@[]);
        assert(![x waitForDVBM] && x.actions.count==0);
        atomic_store(&stopping,false);
        puts("RGB start, refusal, cancellation and DVBM restore OK");
        puts("Profiles, frame cadence and rollover, cancellation, busy, viewer race, profile preservation and HDMI verification OK");
    }
}
