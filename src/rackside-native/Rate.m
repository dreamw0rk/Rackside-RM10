// SPDX-License-Identifier: GPL-3.0-or-later
#import "Rate.h"
#import <TargetConditionals.h>
#include <arpa/inet.h>
#include <errno.h>
#include <stdlib.h>

RNRateReply RNRateReplyFromJSON(NSDictionary *dict,uint64_t expectedNonce,
    unsigned expectedTarget,unsigned expectedLevel) {
    RNRateReply none={0},reply={0};
    if (![dict isKindOfClass:NSDictionary.class]) return none;
    NSString *genStr=dict[@"gen"];
    if (![genStr isKindOfClass:NSString.class] || !genStr.length) return none;
    const char *raw=genStr.UTF8String;
    char *end=NULL;
    errno=0;
    unsigned long long parsed=strtoull(raw,&end,10);
    if (errno || !raw[0] || !end || *end || !parsed) return none;
    NSNumber *v=dict[@"v"], *cur=dict[@"current"], *cap=dict[@"ceiling"], *lvl=dict[@"level"];
    if (![v isKindOfClass:NSNumber.class] || ![cur isKindOfClass:NSNumber.class] ||
        ![cap isKindOfClass:NSNumber.class] || ![lvl isKindOfClass:NSNumber.class]) return none;
    reply.nonce=parsed;
    reply.version=v.unsignedIntValue;
    reply.current=cur.unsignedIntValue;
    reply.ceiling=cap.unsignedIntValue;
    reply.level=lvl.unsignedIntValue;
    if ((reply.version!=1 && reply.version!=2) || reply.level>RNRescue) return none;
    unsigned minCurrent=(reply.level || reply.ceiling<10000) ? 1000u : 10000u;
    if (reply.ceiling<1000 || reply.ceiling>60000 || reply.current<minCurrent || reply.current>reply.ceiling)
        return none;
    if (expectedNonce && (reply.nonce!=expectedNonce || reply.current!=expectedTarget || reply.level!=expectedLevel))
        return none;
    return reply;
}

#if !TARGET_OS_IOS
// Strict known-host checking as for HDMI controls. No password prompt,
// new network service, shell interpolation of addresses or lease writes.
// Drop privileges before accessing the kvmd-owned runtime directory.
static RNRateReply exchange(NSString *ip,uint64_t nonce,unsigned target,unsigned version,unsigned level) {
    RNRateReply none={0},reply={0};
    struct in_addr address;
    char numeric[INET_ADDRSTRLEN];
    if (!ip.length || inet_pton(AF_INET,ip.UTF8String,&address)!=1 ||
        !inet_ntop(AF_INET,&address,numeric,sizeof numeric) || ![ip isEqual:@(numeric)] || (!!target!=!!nonce) ||
        level>2 || (level && version!=2) || (target && (target<(level?1000u:10000u) || target>60000))) return none;
    uint32_t addr=ntohl(address.s_addr);
    if (!(addr>>24==10 || addr>>20==0xac1 || addr>>16==0xc0a8)) return none;
    NSString *cmd=[NSString stringWithFormat:
        @"python3 -IB -c 'import os,socket,pwd,struct\n"
         "p=pwd.getpwnam(\"kvmd\")\n"
         "os.setgroups([]);os.setgid(p.pw_gid);os.setuid(p.pw_uid)\n"
         "os.chdir(\"/run/rm10-moonlight/state\")\n"
         "i=os.lstat(\"hdmi.lease\").st_ino\n"
         "s=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM);s.settimeout(1.4);s.bind(\"\")\n"
         "s.connect(f\"rate-{i}.sock\")\n"
         "n,t,v,l=%llu,%u,%u,%u\n"
         "def call(mode):\n"
         " s.send(struct.pack(\"<QII\",n,t,(0x505a2100|l) if mode==2 else 0))\n"
         " return s.recv(25)\n"
         "if not v:\n"
         " s.settimeout(0.55)\n"
         " try:b=call(2)\n"
         " except socket.timeout:\n"
         "  s.settimeout(1.4);b=call(1)\n"
         "else:b=call(v)\n"
         "if os.lstat(\"hdmi.lease\").st_ino==i:os.write(1,b)'",
         (unsigned long long)nonce,target,version,level];
    NSTask *task=[NSTask new];
    task.executableURL=[NSURL fileURLWithPath:@"/usr/bin/ssh"];
    task.arguments=@[@"-F",@"/dev/null",@"-T",@"-o",@"BatchMode=yes",@"-o",@"ConnectTimeout=3",
        @"-o",@"StrictHostKeyChecking=yes",@"-o",@"UpdateHostKeys=no",@"-o",@"ForwardAgent=no",
        [@"root@" stringByAppendingString:ip],cmd];
    task.standardError=task.standardInput=NSFileHandle.fileHandleWithNullDevice;
    NSPipe *pipe=[NSPipe pipe];
    task.standardOutput=pipe;
    dispatch_semaphore_t done=dispatch_semaphore_create(0);
    task.terminationHandler=^(NSTask *t){ dispatch_semaphore_signal(done); };
    if (![task launchAndReturnError:NULL]) return none;
    if (dispatch_semaphore_wait(done,dispatch_time(DISPATCH_TIME_NOW,6*NSEC_PER_SEC))) {
        if (task.running) [task terminate];
        return none;
    }
    if (task.terminationStatus) return none;
    NSData *data=[pipe.fileHandleForReading readDataOfLength:sizeof(reply)+1];
    if (data.length==16 && version!=2) {
        [data getBytes:&reply length:16]; reply.version=1;
    } else if (data.length==sizeof(reply) && version!=1) {
        [data getBytes:&reply length:sizeof(reply)];
        if (reply.version!=2 || reply.level>RNRescue) return none;
    } else return none;
    if (!reply.nonce || reply.ceiling>60000 || reply.ceiling<10000 || reply.current<(reply.level?1000u:10000u) || reply.current>reply.ceiling ||
        (nonce && (reply.nonce!=nonce || reply.current!=target || reply.level!=level))) return none;
    return reply;
}

// Preserve the original v1 diagnostic API, including its 10 Mbps floor.
RNRateReply RNRateExchange(NSString *ip,uint64_t nonce,unsigned target) {
    return exchange(ip,nonce,target,1,0);
}
#endif

@implementation RNRate {
    RNRateReply _reply;
    NSString *_host;
    RNRateTransport _transport;
    RNLink _link;
    BOOL _pending,_enabled,_inband,_forceSSH;
    unsigned _failures,_retryTicks;
    BOOL _seenVideo;
}
- (instancetype)initWithIP:(NSString *)host {
    return [self initWithIP:host transport:nil];
}
- (instancetype)initWithIP:(NSString *)host transport:(RNRateTransport)transport {
    if ((self=[super init])) {
        _host=[host copy];
        _transport=[transport copy];
    }
    return self;
}
- (unsigned)ceiling { return _reply.ceiling; }
- (void)setPresetKbps:(unsigned)kbps {
    if (kbps && kbps!=10000 && kbps!=30000 && kbps!=60000) return;
    if (kbps==_presetKbps) return;
    _presetKbps=kbps;
    _link=(RNLink){0};
    _failures=_retryTicks=0;
}
- (BOOL)inband { return _inband; }
- (BOOL)unavailable { return _failures>=2; }
- (unsigned)target { return self.unavailable ? 0 : _reply.current; }
- (unsigned)level { return _reply.level; }
- (unsigned)version { return _reply.version; }
- (NSString *)status {
    if (_failures>=2) {
        return _transport ? @"Нет управления битрейтом · проверьте прошивку DVBM" :
            @"Нет управления битрейтом · проверьте SSH и версию DVBM";
    }
    if (_pending || _failures) return @"Проверка битрейта на RM10…";
    if (!_enabled && !_presetKbps) return @"Фиксированный битрейт";
    if (!_enabled && _reply.nonce)
        return [NSString stringWithFormat:@"Цель %.1f Мбит/с · предел сеанса %.1f Мбит/с",_reply.current/1000.,_reply.ceiling/1000.];
    if (!_reply.nonce) return @"Ожидание DVBM";
    NSString *mode=_reply.version==1 ? @"Только битрейт · RC2.9.2" :
        _reply.level==RNRescue ? @"Восстановление · 4:2:0" :
        _reply.level==RNBaseOnly ? @"Перегрузка · 4:2:0" : @"Авто";
    NSString *via=_inband ? @" · in-band" : @"";
    return [NSString stringWithFormat:@"%@%@ · цель %.1f из %.1f Мбит/с",mode,via,_reply.current/1000.,_reply.ceiling/1000.];
}
- (void)sample:(BOOL)enabled rtt:(int)rtt variation:(unsigned)v gaps:(unsigned)gaps
        frames:(unsigned)frames traffic:(RNTraffic)traffic {
    if (_enabled!=enabled) {
        _enabled=enabled; _link=(RNLink){0}; _failures=_retryTicks=0;
    }
    _seenVideo|=frames || traffic.packets;
    if (!_seenVideo || _pending || (!enabled && !_presetKbps && !_reply.nonce)) return;
    if (_retryTicks) { _retryTicks--; return; }
    uint64_t nonce=_reply.nonce;
    unsigned version=_reply.version;
    RNRateReply effective=_reply;
    if (_presetKbps) effective.ceiling=MIN(_presetKbps,effective.ceiling);
    RNRatePlan plan=enabled && nonce ? RNPlan(&_link,effective,rtt,v,gaps,frames,traffic) :
                                      (RNRatePlan){effective.ceiling,RNFull};
    if (nonce && plan.kbps==_reply.current && plan.level==_reply.level && !_failures) return;
    _pending=YES;
#if !TARGET_OS_IOS
    NSString *host=_host;
#endif
    RNRateTransport transport=_transport;
    // A preset alone may use the paired video control channel, never SSH.
    BOOL presetOnly=_presetKbps && !enabled;
    BOOL forceSSH=_forceSSH && !presetOnly;
    __weak RNRate *owner=self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{
        if (!owner) return;
        RNRateReply reply={0};
        BOOL usedInband=NO, fallback=NO;
        if (transport && !forceSSH) {
            reply=transport(nonce,plan.kbps,version,plan.level,rtt,v,gaps,frames,&fallback);
            if (reply.nonce) usedInband=YES;
        }
#if !TARGET_OS_IOS
        if (!presetOnly && !reply.nonce && (!transport || fallback || forceSSH)) {
            reply=exchange(host,nonce,plan.kbps,version,plan.level);
        }
#endif
        dispatch_async(dispatch_get_main_queue(),^{
            RNRate *s=owner;
            if (!s) return;
            s->_pending=NO;
            if (fallback && !presetOnly) s->_forceSSH=YES;
            if (reply.nonce) {
                s->_reply=reply; s->_failures=0; s->_inband=usedInband;
            } else if (++s->_failures>=2) s->_retryTicks=9;
        });
    });
}
@end
