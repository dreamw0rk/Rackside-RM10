// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

typedef void (^PZReply)(NSDictionary *);
typedef BOOL (^PZConnected)(void);
typedef void (^PZCall)(pid_t, NSString *, NSString *, NSDictionary *, PZConnected, PZReply);

// One endpoint for the duration of the local opt-in. Calls arrive on the
// main queue. Waiting for the peer, serialisation and I/O never run there.
@interface PZChannel : NSObject
- (instancetype)initWithHandler:(PZCall)handler;
- (void)stop;
@end
