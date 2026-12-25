// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "RemoteKeys.h"

enum { RNTextLimit=4096, RNShortcutCount=6 };
typedef NS_ENUM(NSInteger, RNLayoutSwitch) {
    RNNoSwitch, RNWinSpace, RNAltShift, RNCtrlShift, RNCtrlSpace
};
static inline RNChord RNLayoutChord(RNLayoutSwitch method) {
    switch (method) {
        case RNWinSpace: return RNSystemChord(RNChangeLanguage);
        case RNAltShift: return (RNChord){0xa0,MODIFIER_ALT};
        case RNCtrlSpace: return (RNChord){0x20,MODIFIER_CTRL};
        case RNCtrlShift: return (RNChord){0xa0,MODIFIER_CTRL};
        default: return (RNChord){0};
    }
}
typedef struct { RNChord chord; BOOL change; } RNTypingStep;
typedef NS_ENUM(NSInteger,RNKeySet) { RNAstraKeys, RNCitrixKeys, RNNoKeys };

@interface RNTypingPlan : NSObject
@property(nonatomic,readonly) NSUInteger count, characters, switches;
@property(nonatomic,readonly) NSString *problem;
- (instancetype)initWithText:(NSString *)text russian:(BOOL)ru method:(RNLayoutSwitch)method multiline:(BOOL)multiline;
- (RNTypingStep)step:(NSUInteger)index;
- (void)clear;
@end

// A row contains only three numbers: local US key, remote VK, modifier mask.
// A zero local key disables that row. The source always requires Option+Command.
NSArray<NSNumber *> *RNSourceKeys(void);
NSArray<NSNumber *> *RNTargetKeys(void);
NSString *RNTargetTitle(unsigned vk);
NSString *RNChordTitle(RNChord chord);
NSString *RNMapProblem(id rows);
NSArray *RNDefaultMap(RNKeySet set);
NSArray *RNRows(NSDictionary *settings,RNKeySet set);
RNChord RNRowChord(NSArray *row);
