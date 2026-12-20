// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import "StreamSettings.h"

static inline BOOL PRBoardValidProfile(NSDictionary *q) {
    if (![q isKindOfClass:NSDictionary.class] || ![RNResolutions() containsObject:q[@"resolution"]]) return NO;
    for (NSString *key in @[@"adaptive",@"cap",@"boost",@"aux",@"idle",@"repeat",@"wait"]) {
        NSNumber *n=q[key];
        if (![n isKindOfClass:NSNumber.class] || n.doubleValue!=n.intValue) return NO;
    }
    return [@[@0,@1] containsObject:q[@"adaptive"]] &&
      [@[@0,@10,@20,@30,@40,@50,@60] containsObject:q[@"cap"]] &&
      [@[@0,@3,@6,@9,@12] containsObject:q[@"boost"]] &&
      [@[@5,@10,@15,@20,@25,@30] containsObject:q[@"aux"]] &&
      [q[@"idle"] intValue]>=150 && [q[@"idle"] intValue]<=2000 &&
      [q[@"repeat"] intValue]>=500 && [q[@"repeat"] intValue]<=10000 &&
      [q[@"wait"] intValue]>=0 && [q[@"wait"] intValue]<=3500;
}

static inline BOOL PRBoardValidStatus(NSDictionary *d) {
    if (![d isKindOfClass:NSDictionary.class] || !PRBoardValidProfile(d[@"video"])) return NO;
    if (![d[@"signal"] isKindOfClass:NSString.class]) return NO;
    if (![@[@"normal",@"dvbm"] containsObject:d[@"requested"]]) return NO;
    if (![@[@"off",@"normal",@"dvbm",@"rgb444"] containsObject:d[@"ready"]]) return NO;
    for (NSString *key in @[@"session",@"busy",@"videoFallback",@"running"])
        if (![@[@0,@1] containsObject:d[key]]) return NO;
    return YES;
}

static inline BOOL PRBoardIdle(NSDictionary *d) {
    return PRBoardValidStatus(d) && [d[@"running"] boolValue] && ![d[@"ready"] isEqual:@"off"] &&
        ![d[@"busy"] boolValue] && ![d[@"session"] boolValue] && ![d[@"videoFallback"] boolValue];
}

// A 200 can describe a pending restart or a fallback to the previous profile.
static inline BOOL PRBoardConfirmed(NSDictionary *before, NSDictionary *after, NSString *target, BOOL adaptive) {
    if (!PRBoardIdle(before) || !PRBoardIdle(after) || ![RNResolutions() containsObject:target] ||
        ![after[@"signal"] isEqual:target] || ![after[@"requested"] isEqual:before[@"requested"]] ||
        [after[@"ready"] isEqual:@"rgb444"] || (adaptive && ![after[@"ready"] isEqual:@"dvbm"])) return NO;
    NSMutableDictionary *expected=[before[@"video"] mutableCopy];
    expected[@"resolution"]=target;
    expected[@"adaptive"]=@(adaptive);
    return [after[@"video"] isEqual:expected];
}

static inline BOOL PRBoardRGBConfirmed(NSDictionary *before, NSDictionary *after, NSString *target) {
    return PRBoardIdle(before) && PRBoardIdle(after) && [after[@"ready"] isEqual:@"rgb444"] &&
        [after[@"signal"] isEqual:target] && [after[@"video"] isEqual:before[@"video"]];
}

static inline NSString *PRBoardVideoAction(NSDictionary *currentVideo, NSString *resolution, BOOL adaptive) {
    if (!PRBoardValidProfile(currentVideo) || ![RNResolutions() containsObject:resolution]) return nil;
    if (adaptive && [resolution isEqual:@"3440x1440"]) return nil;
    return [NSString stringWithFormat:@"video.%@.%d.%d.%d.%d.%d.%d.%d",
        resolution, (int)adaptive,
        [currentVideo[@"cap"] intValue], [currentVideo[@"boost"] intValue],
        [currentVideo[@"aux"] intValue], [currentVideo[@"idle"] intValue],
        [currentVideo[@"repeat"] intValue], [currentVideo[@"wait"] intValue]];
}

static inline NSString *PRBoardSummary(NSDictionary *status) {
    if (!PRBoardValidStatus(status)) return @"Нажмите, чтобы запросить";
    if (![status[@"running"] boolValue]) return @"Остановлен";
    if ([status[@"busy"] boolValue]) return @"Проверка видеосигнала…";
    NSString *ready=status[@"ready"];
    if (![RNResolutions() containsObject:status[@"signal"]]) return @"Сигнал HDMI не подтверждён";
    NSString *sig=RNSizeTitle(RNSize(status[@"signal"]));
    if ([ready isEqual:@"rgb444"])
        return [NSString stringWithFormat:@"RGB 4:4:4 · %@", sig];
    if ([ready isEqual:@"dvbm"]) {
        BOOL adaptive=[status[@"video"][@"adaptive"] boolValue];
        return [NSString stringWithFormat:@"DVBM · %@%@", sig, adaptive ? @" · Adaptive 4:2:2" : @""];
    }
    if ([ready isEqual:@"off"]) return @"Остановлен";
    return [NSString stringWithFormat:@"Обычный · %@", sig];
}

static inline NSString *PRBoardErrorMessage(NSInteger httpStatus, NSString *errText, BOOL isRGB) {
    if (httpStatus==200) return @"Не удалось проверить ответ RM10. Запросите состояние платы ещё раз.";
    if (httpStatus==404)
        return @"In-band управление отключено на RM10 (нужен /userdata/system/rm10-hevc/inband-control).";
    if (httpStatus==409) {
        if ([errText isEqual:@"Close web KVM and wait for HDMI capture to stop."])
            return @"Захват HDMI занят. Закройте веб-KVM и повторите попытку.";
        return errText.length ? errText : @"RM10 занят. Завершите текущий сеанс перед сменой режима.";
    }
    if (isRGB)
        return errText.length ? errText : @"RM10 не запустил RGB 4:4:4. Нужны DVBM, Adaptive 4:2:2 при 2304 × 1440 и отключённый loop-out.";
    if (httpStatus==0)
        return @"RM10 не ответил. Проверьте сеть и сопряжение.";
    return errText.length ? errText : [NSString stringWithFormat:@"Ошибка управления платой (%ld).", (long)httpStatus];
}
