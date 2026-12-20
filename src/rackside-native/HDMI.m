// SPDX-License-Identifier: GPL-3.0-or-later
#import "HDMI.h"
#import <unistd.h>

@interface RNBoard ()
@property(nonatomic,copy,readwrite) NSString *problem;
@property(nonatomic) BOOL captureHeld;
@end

@implementation RNBoard {
    NSString *_host;
    Control *_control;
    BOOL _forceSSH;
}
- (instancetype)initWithHost:(NSString *)host {
    return [self initWithHost:host control:nil];
}
- (instancetype)initWithHost:(NSString *)host control:(Control *)control {
    if (!(self=[super init]) || ![Control valid:host] ||
        [host rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@"0123456789."].invertedSet].location!=NSNotFound)
        return nil;
    _host=[host copy];
    _control=control;
    return self;
}

// Re-serialize only validated numeric fields. Never put remote text into
// the SSH command. Keep every other controller preference unchanged.
static BOOL validProfile(NSDictionary *q) {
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
static BOOL validBoardStatus(NSDictionary *d) {
    return [d isKindOfClass:NSDictionary.class] && validProfile(d[@"video"]) &&
        [d[@"signal"] isKindOfClass:NSString.class] &&
        [@[@"normal",@"dvbm"] containsObject:d[@"requested"]] &&
        [d[@"session"] isKindOfClass:NSNumber.class] && [d[@"busy"] isKindOfClass:NSNumber.class] &&
        [d[@"videoFallback"] isKindOfClass:NSNumber.class] && [d[@"running"] isKindOfClass:NSNumber.class];
}
- (NSDictionary *)request:(NSString *)action {
    BOOL read=[action isEqual:@"status"];
    BOOL wide=[action isEqual:@"start444wide"];
    BOOL rgb=wide || [action isEqual:@"start444"];
    if (_control.paired && !_forceSSH) {
        NSInteger code=0;
        NSString *errText=nil;
        NSDictionary *d=[_control boardRequest:action httpStatus:&code errorText:&errText];
        if (code==404) {
            _forceSSH=YES;
        } else {
            if (atomic_load(&stopping)) {
                self.problem=@"Подключение отменено";
                return nil;
            }
            if (code==200 && d) {
                if (rgb) return @{@"started":@YES};
                if (validBoardStatus(d)) return d;
                self.problem=@"Профиль видеосервера не распознан. Для просмотра выберите «Авто».";
                return nil;
            }
            if (!read && code==409 &&
                [errText isEqual:@"Close web KVM and wait for HDMI capture to stop."]) {
                self.captureHeld=YES;
                self.problem=@"Захват HDMI занят. Закройте веб-KVM и повторите подключение.";
                return nil;
            }
            if (rgb) {
                self.problem=wide ? @"RM10 не подтвердил RGB888 2304 × 1440. Нужна служба RGB Wide. Дождитесь возврата DVBM." : @"RM10 не запустил RGB888. Проверьте прошивку RC2.5, сигнал HDMI и выход loop-out.";
                return nil;
            }
            self.problem=read ? @"RM10 не ответил на запрос состояния HDMI. Для просмотра выберите «Авто»." :
                @"RM10 не подтвердил смену HDMI. Закройте веб-KVM и проверьте сигнал на RM10.";
            return nil;
        }
    }
    NSTask *task=[NSTask new];
    task.executableURL=[NSURL fileURLWithPath:@"/usr/bin/ssh"];
    NSArray *options=@[@"-F",@"/dev/null",@"-T",@"-o",@"BatchMode=yes",@"-o",@"ConnectTimeout=4",
        @"-o",@"StrictHostKeyChecking=yes",@"-o",@"UpdateHostKeys=no",@"-o",@"ForwardAgent=no",
        @"-o",@"ServerAliveInterval=5",@"-o",@"ServerAliveCountMax=3",
        [@"root@" stringByAppendingString:_host]];
    NSArray *command=rgb ? @[@"/usr/bin/systemctl",@"start",wide ? @"rm10-rgb-wide.service" : @"rm10-rgb.service"] :
        @[@"/usr/libexec/rm10/hevc/moonlight",@"web",action];
    task.arguments=[options arrayByAddingObjectsFromArray:command];
    NSPipe *out=[NSPipe pipe];
    task.standardOutput=out;
    task.standardInput=NSFileHandle.fileHandleWithNullDevice;
    NSPipe *errors=[NSPipe pipe];
    task.standardError=errors;
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    task.terminationHandler=^(NSTask *finished){ dispatch_semaphore_signal(done); };
    if (![task launchAndReturnError:NULL]) {
        self.problem=@"Не удалось запустить SSH. Для просмотра выберите «Авто».";
        return nil;
    }
    int64_t waitNS=(int64_t)(read?12:125)*NSEC_PER_SEC;
    int64_t elapsed=0;
    const int64_t slice=250*NSEC_PER_MSEC;
    BOOL finished=NO;
    while (elapsed<waitNS) {
        if (!dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,slice))) {
            finished=YES;
            break;
        }
        if (atomic_load(&stopping)) break;
        elapsed+=slice;
    }
    if (!finished) {
        if (task.running) [task terminate];
        self.problem=atomic_load(&stopping) ? @"Подключение отменено" :
            @"RM10 не ответил вовремя. Проверьте HDMI или подключитесь в режиме «Авто».";
        return nil;
    }
    if (task.terminationStatus) {
        if (rgb) {
            self.problem=wide ? @"RM10 не подтвердил RGB888 2304 × 1440. Нужна служба RGB Wide. Дождитесь возврата DVBM." : @"RM10 не запустил RGB888. Проверьте прошивку RC2.5, сигнал HDMI и выход loop-out.";
            return nil;
        }
        // Only the controller's explicit preflight refusal is safe to
        // retry. A timeout or lost SSH connection may follow an EDID write.
        if (!read && task.terminationStatus==2) {
            NSData *error=[errors.fileHandleForReading readDataOfLength:1024];
            NSString *message=[[NSString alloc] initWithData:error encoding:NSUTF8StringEncoding];
            if ([[message stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]
                    isEqual:@"Close web KVM and wait for HDMI capture to stop."]) {
                self.captureHeld=YES;
                self.problem=@"Захват HDMI занят. Закройте веб-KVM и повторите подключение.";
                return nil;
            }
        }
        self.problem=read ? @"Для смены HDMI нужен SSH с доверенным ключом. Для просмотра выберите «Авто»." :
            @"RM10 не подтвердил смену HDMI. Закройте веб-KVM и проверьте сигнал на RM10.";
        return nil;
    }
    if (rgb) return @{@"started":@YES};
    NSData *data=[out.fileHandleForReading readDataOfLength:8192];
    NSDictionary *d=data.length && data.length<8192 ? [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL] : nil;
    if (!validBoardStatus(d)) {
        self.problem=@"Профиль видеосервера не распознан. Для просмотра выберите «Авто».";
        return nil;
    }
    return d;
}
- (NSDictionary *)status { return [self request:@"status"]; }
- (BOOL)available:(NSDictionary *)d {
    if (!d) return NO;
    if ([d[@"session"] boolValue]) self.problem=@"Завершите текущий сеанс Moonlight перед сменой HDMI.";
    else if ([d[@"busy"] boolValue]) self.problem=@"RM10 проверяет видеотракт. Повторите подключение чуть позже.";
    else if (![d[@"running"] boolValue]) self.problem=@"Запустите Moonlight на RM10.";
    else if ([d[@"videoFallback"] boolValue]) self.problem=@"Сначала проверьте сохранённый видеопрофиль RM10.";
    else return YES;
    return NO;
}
- (BOOL)beginRGB { return [self beginRGBWide:NO]; }
- (BOOL)beginRGBWide:(BOOL)wide {
    self.problem=nil;
    for (int i=0;i<10;i++) {
        NSDictionary *d=[self status];
        if (!d) return NO;
        if (![d[@"session"] boolValue] && ![d[@"busy"] boolValue]) {
            if (![self available:d]) return NO;
            if (![d[@"ready"] isEqual:@"dvbm"] || ![d[@"video"][@"adaptive"] boolValue] ||
                ![d[@"signal"] isEqual:@"2304x1440"] || ![d[@"video"][@"resolution"] isEqual:@"2304x1440"]) {
                self.problem=@"Для RGB сначала включите DVBM и Adaptive 4:2:2 при 2304 × 1440 на RM10.";
                return NO;
            }
            if (atomic_load(&stopping) || ![self request:wide ? @"start444wide" : @"start444"]) return NO;
            NSDictionary *after=[self status];
            if (![self available:after]) return NO;
            if ([after[@"signal"] isEqual:wide ? @"2304x1440" : @"1920x1080"] &&
                [after[@"ready"] isEqual:@"rgb444"] && [after[@"video"] isEqual:d[@"video"]])
                return YES;
            self.problem=@"Сигнал RGB888 не подтверждён. Дождитесь возврата основного режима.";
            return NO;
        }
        if (atomic_load(&stopping)) break;
        sleep(1);
    }
    self.problem=@"RM10 занят. Закройте другие сеансы и повторите подключение.";
    return NO;
}
static BOOL confirmedDVBM(NSDictionary *d) {
    return [d[@"signal"] isEqual:@"2304x1440"] && [d[@"ready"] isEqual:@"dvbm"] &&
           [d[@"video"][@"resolution"] isEqual:@"2304x1440"] && [d[@"video"][@"adaptive"] boolValue] &&
           [d[@"busy"] isEqual:@NO] && [d[@"session"] isEqual:@NO] && [d[@"running"] isEqual:@YES] &&
           [d[@"videoFallback"] isEqual:@NO];
}
- (BOOL)dvbmReady {
    return confirmedDVBM([self status]);
}
- (BOOL)waitForDVBM {
    uint64_t deadline=nowUS()+100000000;
    while (nowUS()<deadline) {
        if (atomic_load(&stopping)) {
            self.problem=@"Подключение отменено";
            return NO;
        }
        NSDictionary *d=[self status];
        if (!d) return NO;
        if (confirmedDVBM(d)) return YES;
        for (int i=0;i<4 && !atomic_load(&stopping);i++) usleep(250000);
    }
    self.problem=@"RM10 пока не подтвердил возврат DVBM. Проверьте HDMI перед следующим сеансом.";
    return NO;
}
- (BOOL)prepare:(NSString *)target color:(BOOL)color confirm:(RNConfirmHDMI)confirm {
    self.problem=nil;
    if ([target isEqual:@"auto"]) return YES;
    if (![RNResolutions() containsObject:target]) { self.problem=@"Неподдерживаемое разрешение"; return NO; }
    NSDictionary *before=[self status];
    if (![self available:before]) return NO;
    NSString *from=before[@"signal"];
    NSArray *profiles=[before[@"dvbmModes"] isKindOfClass:NSArray.class] ? before[@"dvbmModes"] : @[@"2304x1440"];
    if ([target isEqual:@"3440x1440"] && (![before[@"hdmiModes"] isKindOfClass:NSArray.class] ||
            ![before[@"hdmiModes"] containsObject:target])) {
        self.problem=@"Для 3440 × 1440 нужна обновлённая прошивка RM10.";
        return NO;
    }
    BOOL useColor=color && ![target isEqual:@"3440x1440"] && [profiles containsObject:target] && [before[@"requested"] isEqual:@"dvbm"];
    if ([target isEqual:from] && (!useColor || [before[@"video"][@"adaptive"] boolValue])) return YES;
    NSDictionary *q=before[@"video"];
    if (![from isEqual:q[@"resolution"]]) {
        self.problem=@"Сигнал HDMI отличается от профиля RM10. Выберите «Авто» и проверьте разрешение компьютера.";
        return NO;
    }
    if (!confirm || !confirm(from,target,useColor)) { self.problem=@"Смена разрешения отменена"; return NO; }
    if (atomic_load(&stopping)) { self.problem=@"Подключение отменено"; return NO; }
    NSString *action=[NSString stringWithFormat:@"video.%@.%d.%d.%d.%d.%d.%d.%d",target,(int)useColor,
        [q[@"cap"] intValue],[q[@"boost"] intValue],[q[@"aux"] intValue],
        [q[@"idle"] intValue],[q[@"repeat"] intValue],[q[@"wait"] intValue]];
    // The previous Moonlight lease can disappear several seconds before
    // the driver releases the video nodes. Never force a viewer off them.
    NSDictionary *after=nil;
    uint64_t deadline=nowUS()+16000000;
    for (int retry=0;retry<=8;retry++) {
        if (retry) {
            if (nowUS()>=deadline) return NO;
            sleep(1);
        }
        NSDictionary *again=[self status];
        if (![self available:again]) return NO;
        if (![q isEqual:again[@"video"]] || ![from isEqual:again[@"signal"]] ||
            ![before[@"requested"] isEqual:again[@"requested"]]) {
            self.problem=@"Параметры RM10 изменились. Проверьте их перед подключением.";
            return NO;
        }
        if (atomic_load(&stopping)) { self.problem=@"Подключение отменено"; return NO; }
        if (retry && nowUS()>=deadline) return NO;
        self.captureHeld=NO;
        self.problem=nil;
        after=[self request:action];
        if (after || !self.captureHeld) break;
    }
    for (int i=0;after && [after[@"busy"] boolValue] && i<25;i++) {
        sleep(1);
        after=[self status];
    }
    if (![self available:after]) return NO;
    NSMutableDictionary *expected=[q mutableCopy];
    expected[@"resolution"]=target;
    expected[@"adaptive"]=@(useColor);
    if (![after[@"signal"] isEqual:target] || ![expected isEqual:after[@"video"]] ||
        ![before[@"requested"] isEqual:after[@"requested"]]) {
        self.problem=@"Новый сигнал HDMI не подтверждён. Проверьте настройки дисплея на компьютере.";
        return NO;
    }
    return YES;
}
@end
