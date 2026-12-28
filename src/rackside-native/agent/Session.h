// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "../Native.h"

typedef NS_ENUM(unsigned,PZAgentState) { PZAgentOff,PZAgentWaiting,PZAgentPending,PZAgentView,PZAgentControl };

// Lifetime is tied to exactly one Video. This class never launches or
// reconnects a session, and only accepts commands from the approved peer.
@interface PZAgentSession : NSObject
- (instancetype)initWithScreen:(Screen *)screen video:(Video *)video;
@property (nonatomic,readonly) PZAgentState state;
@property (nonatomic,readonly) BOOL granted;
@property (nonatomic,readonly) BOOL paused;
@property (nonatomic,readonly) NSString *code;
@property (nonatomic,readonly) unsigned secondsLeft;
@property (nonatomic,copy) BOOL (^foreground)(void);
@property (nonatomic,copy) void (^changed)(void);
@property (nonatomic,copy) void (^ask)(NSString *code, BOOL control, void (^decide)(BOOL));
- (BOOL)arm;
- (void)pause;
- (void)stop;
@end
