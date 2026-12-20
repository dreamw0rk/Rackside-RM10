// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "Native.h"

// The Moonlight launch size does not change the physical HDMI source. Use
// the same locked, verified EDID operation as the board's settings page.
// No changes on a normal "auto" connection and no SSH password prompts.
typedef BOOL (^RNConfirmHDMI)(NSString *from,NSString *to,BOOL color);
@interface RNBoard : NSObject
@property(nonatomic,copy,readonly) NSString *problem;
- (instancetype)initWithHost:(NSString *)host;
- (instancetype)initWithHost:(NSString *)host control:(Control *)control;
- (NSDictionary *)status;
- (BOOL)beginRGB;
- (BOOL)beginRGBWide:(BOOL)wide;
- (BOOL)waitForDVBM;
- (BOOL)dvbmReady;
- (BOOL)prepare:(NSString *)target color:(BOOL)color confirm:(RNConfirmHDMI)confirm;
@end
