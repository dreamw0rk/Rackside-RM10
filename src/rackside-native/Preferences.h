// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "PrizmaStyle.h"
#import "agent/Session.h"

typedef NS_ENUM(NSInteger,PZPane) { PZGeneralPane, PZImagePane, PZInputPane, PZAgentPane };

@interface PZSetting : NSObject
@property(nonatomic,copy,readonly) NSString *name,*symbol;
@property(nonatomic,copy,readonly) NSArray<NSMenuItem *> *choices;
+ (instancetype)setting:(NSString *)title symbol:(NSString *)glyph items:(NSArray<NSMenuItem *> *)items;
@end

// Copying the registration line is always a user action. This controller
// has no process launcher, transport, channel, or reference to the video.
NSString *PZAgentRegistration(NSString *helper,BOOL claude);
@interface PZPreferences : NSWindowController <NSWindowDelegate>
- (instancetype)initWithDefaults:(NSUserDefaults *)defaults
                           pages:(NSArray<NSArray<PZSetting *> *> *)pages
                          helper:(NSString *)helper
                      pasteboard:(NSPasteboard *)board;
@property(nonatomic,copy) BOOL (^validateAction)(NSMenuItem *item);
@property(nonatomic,copy) void (^performAction)(NSMenuItem *item);
@property(nonatomic,readonly) PZPane selectedPane;
- (void)selectPane:(PZPane)index;
- (void)updateProfile:(NSString *)profile state:(PZAgentState)state paused:(BOOL)paused;
- (void)refresh;
@end

@interface PZGrantPanel : NSPanel
- (instancetype)initWithHost:(NSString *)host code:(NSString *)code control:(BOOL)control;
@end

@interface PZStopButton : NSButton
- (void)updateMode:(NSString *)mode code:(NSString *)code remaining:(unsigned)seconds waiting:(BOOL)waiting;
@end
