// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "Profiles.h"

typedef NS_ENUM(NSInteger,RNPathKind) { RNPathUnknown, RNPathLocal, RNPathTunnel };
RNPathKind RNInterfaceKind(NSString *name, BOOL gateway);
RNPathKind RNPathForHost(NSString *host, NSString **interface);
dispatch_source_t RNWatchPaths(dispatch_block_t changed);

// Unknown covers offline and unrelated default routes. Never infer a home
// connection just because the Mac has Wi-Fi or a VPN interface exists.
static inline RNProfile RNChooseProfile(RNProfile current, RNPathKind vpn,
                                        RNPathKind home, BOOL external) {
    if (vpn==RNPathTunnel) return RNVPN;
    if (external) return RNExternal;
    return home==RNPathLocal ? RNHome : current;
}

// Only a scheduled reconnect can wait for a route. Keep the successful
// destination fixed across Wi-Fi/VPN changes and spend no launch attempts
// while the route is missing. A formerly tunneled session stays tunneled.
typedef struct { uint64_t deadline, stableAfter; RNPathKind candidate; } RNPathWait;
typedef NS_ENUM(NSInteger,RNPathResult) { RNRouteReady, RNRouteAbsent, RNRouteSettling, RNRouteExpired };
static inline RNPathResult RNCheckReturnPath(RNPathWait *s,RNPathKind previous,RNPathKind current,uint64_t now) {
    if (previous==RNPathUnknown) return RNRouteReady; // gateway or unavailable route lookup
    if (s->deadline && now>=s->deadline) return RNRouteExpired;
    if (current==RNPathUnknown || (previous==RNPathTunnel && current!=RNPathTunnel)) {
        if (!s->deadline) s->deadline=now+90000000;
        s->stableAfter=0;
        return RNRouteAbsent;
    }
    if (!s->deadline) return RNRouteReady;
    if (!s->stableAfter || current!=s->candidate) {
        s->stableAfter=now+350000;
        s->candidate=current;
    }
    return now>=s->stableAfter ? RNRouteReady : RNRouteSettling;
}
