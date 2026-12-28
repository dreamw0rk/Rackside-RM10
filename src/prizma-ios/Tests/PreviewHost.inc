// SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>
#import "PhoneDesign.h"
#import "ConnectionsUI.h"
#import "MobileProfile.h"
#include <assert.h>
#include <stdlib.h>

static unsigned opened,verified;
static NSUserDefaults *sandbox;
@interface Session : NSObject
@property(class,readonly) BOOL busy;
@end
@implementation Session
+ (BOOL)busy {return NO;}
@end
@interface Control : NSObject
@property(readonly) BOOL paired,occupied;
@property(readonly) NSString *problem;
- (instancetype)initWithHost:(NSString *)host;
+ (BOOL)valid:(NSString*)host;
- (BOOL)check;
- (BOOL)pair:(NSString *)pin;
@end
@implementation Control
- (instancetype)initWithHost:(NSString *)host { return [super init];}
- (BOOL)paired {return YES;}
- (BOOL)check {++verified;return YES;}
- (BOOL)pair:(NSString *)pin { abort(); }
+ (BOOL)valid:(NSString*)host {return YES;}
@end
NSArray *PRPairedHosts(void) {return @[@"192.168.10.23",@"10.0.0.8",@"172.16.0.4"];}
BOOL PRForgetProfile(NSString *s) {abort();}
void PRPresentSession(UIViewController *owner, PRConnectionStore *store, PRConnection *item) {++opened;}
void PRCheckHardware(UIViewController *owner) {abort();}
void PRShowHelp(UIViewController *owner) {abort();}
static void showMessage(UIViewController *owner,NSString *title,NSString *message){NSLog(@"Fixture message %@",title);}
