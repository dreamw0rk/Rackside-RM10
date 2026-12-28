// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#import "KeyboardTools.h"

typedef NS_ENUM(NSInteger,PZStripAction) {
    PZInput, PZQuality, PZLanguage, PZMagnify, PZCopy, PZPaste,
    PZStats, PZDevice, PZPin, PZClose, PZFavorites, PZSendFavorite, PZRejoin, PZAgentAccess
};
NSArray<NSString *> *PZPresetNames(void);
NSArray<NSNumber *> *PZPresetTags(void);
NSArray<NSNumber *> *PZFavoriteDefaults(void);
NSString *PZFavoriteTitle(NSInteger tag, NSArray *rows);
BOOL PZAtRevealEdge(NSPoint point, NSRect bounds);

@interface PZSessionStrip : NSVisualEffectView
@property(nonatomic,copy) void (^action)(PZStripAction,NSControl *);
@property(nonatomic,copy) NSString *note;
@property(nonatomic,readonly) NSButton *rejoin;
- (void)showRejoin:(BOOL)pending;
@property(nonatomic,readonly) NSPopUpButton *quality;
@property(nonatomic,readonly) NSArray<NSButton *> *keys;
- (void)configureKeys:(NSArray *)tags rows:(NSArray *)rows;
- (void)updateInput:(BOOL)forwarding typing:(BOOL)typing language:(NSString *)language
               lens:(BOOL)lens available:(BOOL)available pinned:(BOOL)pinned;
@end
