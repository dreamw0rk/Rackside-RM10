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
