// SPDX-License-Identifier: GPL-3.0-or-later
#import "../StreamSettings.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>

int main(void) {
    @autoreleasepool {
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
        assert(RNMbps(150)==150 && RNMbps(100)==100 && RNMbps(120)==120 && RNMbps(151)==60);
        assert(RNChromaForSize(RNSize(@"1920x1080"),RNChromaAuto)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"1920x1080"),RNAdaptive422)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"2304x1440"),RNAdaptive444)==RNBase);
        assert(RNChromaForSize(RNSize(@"2304x1440"),RNChromaAuto)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"1920x1200"),RNChromaAuto)==RNAdaptive422);
        assert(RNChromaForSize(RNSize(@"2560x1440"),RNChromaAuto)==RNAdaptive422);
        RNDisplayGate gate={0};
        for (NSNumber *n in @[@60,@30,@15,@20,@60]) {
            unsigned renders=0;
            for (unsigned i=0;i<600;i++) renders+=RNShouldRender(&gate,n.unsignedIntValue,UINT_MAX-65+i);
            assert(renders==n.unsignedIntValue*10);
        }
        assert(RNDisplayFPS(120)==120);
        assert(RNWireFPSFor(CGSizeMake(1920,1080),120)==120);
        assert(RNWireFPSFor(CGSizeMake(2304,1440),120)==60);
        assert(RNSupportedWireRate(1920,1080,120) && !RNSupportedWireRate(2304,1440,120));
        assert(RNSupportedWireRate(2304,1440,60) && !RNSupportedWireRate(1920,1080,90));
        for (NSNumber *n in @[@120,@60,@30,@20,@15,@120]) {
            unsigned renders=0;
            for (unsigned i=0;i<1200;i++) renders+=RNShouldRenderWire(&gate,120,n.unsignedIntValue,UINT_MAX-65+i);
            assert(renders==n.unsignedIntValue*10);
        }
        {
            unsigned renders=0;
            for (unsigned i=0;i<600;i++) renders+=RNShouldRenderWire(&gate,60,120,UINT_MAX-65+i);
            assert(renders==600);
        }
        for (NSNumber *n in @[@60,@30,@15,@20,@60]) {
            unsigned renders=0;
            for (unsigned i=0;i<400;i++) renders+=RNRenderUltra(&gate,n.unsignedIntValue,UINT_MAX-65+i);
            assert(renders==MIN(n.unsignedIntValue,40u)*10);
        }
        assert([RNMatchDisplay(CGSizeMake(3440,1440)) isEqual:@"3440x1440"]);
        puts("Profiles, 60/120 Hz transport, frame cadence and rollover OK");
    }
}
