// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#include <Limelight.h>

// Keys are Windows virtual key values on the wire. The host selects the
// layout. This table deliberately excludes shortcuts owned by Prizma/macOS.
typedef struct { uint8_t vk,modifiers; } RNChord;
typedef NS_ENUM(NSInteger,RNRemoteCommand) {
    RNTaskSwitch=1,RNTaskManager,RNRemoteEnd,RNRemoteDelete,RNChangeLanguage,
    RNShowDesktop,RNRemoteStart,RNRemoteBreak,RNLocalRelease
};
static inline RNChord RNSystemChord(RNRemoteCommand action){
    switch (action) {
        case RNTaskSwitch: return (RNChord){9,MODIFIER_ALT};
        case RNTaskManager: return (RNChord){0x1b,MODIFIER_CTRL|MODIFIER_SHIFT};
        case RNRemoteEnd: return (RNChord){0x23,MODIFIER_CTRL|MODIFIER_ALT};
        case RNRemoteDelete: return (RNChord){0x2e,MODIFIER_CTRL|MODIFIER_ALT};
        case RNChangeLanguage: return (RNChord){0x20,MODIFIER_META};
        case RNShowDesktop: return (RNChord){'D',MODIFIER_META};
        case RNRemoteStart: return (RNChord){0x5b,0};
        case RNRemoteBreak: return (RNChord){0x13,MODIFIER_CTRL|MODIFIER_ALT};
        default: return (RNChord){0};
    }
}
static inline RNChord RNMacChord(unsigned key,NSEventModifierFlags f){
    f&=NSEventModifierFlagCommand|NSEventModifierFlagControl|NSEventModifierFlagOption|
        NSEventModifierFlagShift|NSEventModifierFlagFunction;
    if (key==6 && f==(NSEventModifierFlagCommand|NSEventModifierFlagShift))
        return (RNChord){'Y',MODIFIER_CTRL};
    if (f!=NSEventModifierFlagCommand) return (RNChord){0};
    switch(key){
        case 0: return (RNChord){'A',MODIFIER_CTRL};
        case 7: return (RNChord){'X',MODIFIER_CTRL};
        case 8: return (RNChord){'C',MODIFIER_CTRL};
        case 9: return (RNChord){'V',MODIFIER_CTRL};
        case 6: return (RNChord){'Z',MODIFIER_CTRL};
        case 3: return (RNChord){'F',MODIFIER_CTRL};
        case 1: return (RNChord){'S',MODIFIER_CTRL};
        default: return (RNChord){0};
    }
}
static inline NSInteger RNScrollPercent(NSInteger value){
    return (value==50 || value==150 || value==200) ? value : 100;
}
static inline double RNScrollScale(BOOL precise,NSInteger percent,BOOL reverse){
    return (precise?3.:120.)*RNScrollPercent(percent)/100.*(reverse?-1:1);
}
