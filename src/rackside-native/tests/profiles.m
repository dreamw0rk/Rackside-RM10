// SPDX-License-Identifier: GPL-3.0-or-later
#import "Displays.h"
#import "ProfileRoute.h"
#include <assert.h>
#include "SavedHosts.inc"

@interface TestDisplay : NSObject
@property(copy) NSDictionary *deviceDescription;
@end
@implementation TestDisplay
@end
static boolean_t builtIn(CGDirectDisplayID display) { return display==1; }
static void checkMonitors(void) {
    TestDisplay *mac=[TestDisplay new], *left=[TestDisplay new], *right=[TestDisplay new];
    mac.deviceDescription=@{@"NSScreenNumber":@1};
    left.deviceDescription=@{@"NSScreenNumber":@2};
    right.deviceDescription=@{@"NSScreenNumber":@3};
    NSArray *internal=@[mac], *one=@[left,mac], *two=@[mac,right,left], *removed=@[mac,right];
    assert(!RNSingleExternal(internal,builtIn));
    assert(RNSingleExternal(one,builtIn)==(id)left);
    assert(!RNSingleExternal(two,builtIn));
    assert(RNSingleExternal(removed,builtIn)==(id)right);
}

int main(int argc,const char **argv) {
    @autoreleasepool {
        assert(argc==3);
        NSString *suite=[@"local.mindw0rk.Prizma.test-profiles." stringByAppendingString:@(argv[1])];
        NSUserDefaults *defaults=[[NSUserDefaults alloc] initWithSuiteName:suite];
        if (!strcmp(argv[2],"create")) {
            [defaults removePersistentDomainForName:suite];
            [defaults setObject:@"192.168.1.111" forKey:@"Host"];
            [defaults setInteger:50 forKey:@"VideoMbps"];
            [defaults setBool:YES forKey:@"ViewOnly"];
            [defaults setBool:NO forKey:@"Reconnect"];
            [defaults setObject:@"1920x1200" forKey:@"HDMIMode"];
            RNProfiles *profiles=[[RNProfiles alloc] initWithDefaults:defaults];
            assert(profiles.active==RNHome && ![profiles boolForKey:@"Reconnect"]);
            assert([profiles integerForKey:@"ScaleMode"]==1);
            assert(![profiles boolForKey:@"TextColor"]);
            [profiles update:@{@"ScaleMode":@0,@"TextColor":@YES}];
            [profiles select:RNVPN];
            assert([profiles integerForKey:@"ScaleMode"]==1);
            assert(![profiles boolForKey:@"TextColor"]);
            [profiles update:@{@"ScaleMode":@3}];
            assert([profiles boolForKey:@"ViewOnly"] && [profiles integerForKey:@"VideoMbps"]==30);
            [profiles update:@{@"Host":@"10.0.0.12",@"VideoMbps":@20,@"DisplayFPS":@30,
                @"NoMomentum":@YES,@"ViewOnly":@NO,@"PairedProfiles":@{@"test":@"secret"}}];
            assert(!profiles.settings[@"PairedProfiles"]);
            [profiles select:RNExternal];
            [profiles update:@{@"SessionDisplay":@"display-123",@"Host":@"",@"ChromaMode":@422,@"SourceColor":@1}];
            [defaults setInteger:10 forKey:@"VideoMbps"]; // simulate launching 0.16
        } else {
            RNProfiles *profiles=[[RNProfiles alloc] initWithDefaults:defaults];
            assert([profiles integerForKey:@"SourceColor"]==1);
            assert(profiles.active==RNExternal && [profiles boolForKey:@"ViewOnly"]);
            assert([profiles integerForKey:@"ChromaMode"]==422 && [profiles boolForKey:@"EnterFullscreen"]);
            assert([[profiles stringForKey:@"SessionDisplay"] isEqual:@"display-123"]);
            assert([[profiles stringForKey:@"Host"] isEqual:@""]);
            [profiles select:RNHome];
            assert([profiles boolForKey:@"TextColor"]);
            assert(![profiles integerForKey:@"SourceColor"] && ![profiles integerForKey:@"ScaleMode"]);
            assert([profiles integerForKey:@"VideoMbps"]==50 && [profiles boolForKey:@"ViewOnly"]);
            assert([[profiles stringForKey:@"HDMIMode"] isEqual:@"1920x1200"]);
            assert([[profiles stringForKey:@"Host"] isEqual:@"192.168.1.111"]);
            [profiles select:RNVPN];
            assert([[profiles stringForKey:@"Host"] isEqual:@"10.0.0.12"]);
            assert([profiles integerForKey:@"ScaleMode"]==3 && ![profiles boolForKey:@"TextColor"]);
            assert([profiles integerForKey:@"VideoMbps"]==20 && [profiles integerForKey:@"DisplayFPS"]==30);
            assert(![profiles boolForKey:@"ViewOnly"] && [profiles boolForKey:@"NoMomentum"]);
            [profiles select:RNExternal];
            assert([[profiles stringForKey:@"Host"] isEqual:@""]);
            [defaults setObject:@{@"active":@"unknown",@"vpn":@1,@"home":@{@"Host":@1,@"VideoMbps":@[]}}
                forKey:@"PrizmaProfilesV1"];
            profiles=[[RNProfiles alloc] initWithDefaults:defaults];
            assert(profiles.active==RNHome && ![profiles stringForKey:@"Host"] && [profiles integerForKey:@"VideoMbps"]==60);
            [defaults removePersistentDomainForName:suite];
            profiles=[[RNProfiles alloc] initWithDefaults:defaults];
            [profiles update:@{@"Host":@"10.1.1.9"}];
            [profiles select:RNVPN];
            assert([[profiles stringForKey:@"Host"] isEqual:@"10.1.1.9"]);
            [profiles update:@{@"Host":@""}];
            [profiles select:RNHome];
            [profiles select:RNVPN];
            assert([[profiles stringForKey:@"Host"] isEqual:@""]);
            [defaults removePersistentDomainForName:suite];
            checkMonitors();
            checkSavedHosts();
            for (NSString *name in @[@"utun13",@"ppp0",@"ipsec5",@"tap2",@"wg0"])
                assert(RNInterfaceKind(name,YES)==RNPathTunnel);
            assert(RNInterfaceKind(@"en0",NO)==RNPathLocal);
            assert(RNInterfaceKind(@"en8",YES)==RNPathUnknown);
            assert(RNInterfaceKind(@"lo0",NO)==RNPathUnknown);
            assert(RNInterfaceKind(@"utunnel",YES)==RNPathUnknown);
            assert(RNPathForHost(@"invalid",NULL)==RNPathUnknown);
            assert(RNChooseProfile(RNHome,RNPathTunnel,RNPathLocal,YES)==RNVPN);
            assert(RNChooseProfile(RNVPN,RNPathUnknown,RNPathLocal,YES)==RNExternal);
            assert(RNChooseProfile(RNVPN,RNPathUnknown,RNPathLocal,NO)==RNHome);
            assert(RNChooseProfile(RNVPN,RNPathUnknown,RNPathUnknown,NO)==RNVPN);
            puts("Direct, tunnel, gateway, offline and simultaneous external display rules OK");
            puts("Profile persistence across processes, migration, corrupt data and external monitor selection OK");
        }
    }
    return 0;
}
