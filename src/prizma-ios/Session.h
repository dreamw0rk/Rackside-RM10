// SPDX-License-Identifier: GPL-3.0-or-later
#import "Native.h"

@interface MonitorScene : UIResponder <UIWindowSceneDelegate>
@property(nonatomic,strong) UIWindow *window;
@end

@interface Session : UIViewController
+ (BOOL)busy;
- (instancetype)initForHardwareCheck;
- (instancetype)initWithHost:(NSString *)ip mode:(NSString *)mode
                        rate:(unsigned)rate fps:(unsigned)fps color:(RNChroma)color audio:(BOOL)audio;
@property(nonatomic,copy) void (^connected)(void);
@property(nonatomic,copy) void (^ended)(NSString *message);
- (void)stop;
@end
