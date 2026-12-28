// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#import "../prizma-ios/Connections.h"

typedef NS_ENUM(NSInteger,RNConnectionAction) {
    RNAddHost, RNOpenHost, RNInspectHost, RNEditHost, RNFavoriteHost, RNRemoveHost
};

@interface RNConnectionSidebar : NSView <NSSearchFieldDelegate>
@property(nonatomic,copy) void (^action)(RNConnectionAction,PRConnection *);
@property(nonatomic,strong) NSButton *deviceButton,*commandsButton;
@property(nonatomic,getter=isEnabled) BOOL enabled;
- (void)reload:(NSArray<PRConnection *> *)items;
- (void)highlight:(NSString *)host;
- (void)reveal:(NSString *)host;
- (void)focusSearch;
@end

// The editor only edits a draft. The caller checks that the stored entry is
// still current before committing it or acting on a removal request.
@interface RNConnectionEditor : NSObject
@property(nonatomic,readonly) NSAlert *alert;
@property(nonatomic,readonly) PRConnection *draft;
- (instancetype)initWithConnection:(PRConnection *)item address:(NSString *)ip;
- (void)showError:(NSString *)message;
@end
