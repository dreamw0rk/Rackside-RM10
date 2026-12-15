// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Cocoa/Cocoa.h>
#import "StreamConfiguration.h"
#include <stdint.h>
#include <time.h>

void RM10InstallMenu(void);
BOOL RM10Profile(NSString *app);
void RM10Configure(StreamConfiguration *config);
BOOL RM10Enabled(void);
void RM10SetEnabled(BOOL on);
void RM10Ready(uint32_t frame, uint32_t generation, BOOL enhanced);
void RM10Rendered(BOOL enhanced);
BOOL RM10Measuring(void);
uint64_t RM10Now(void);
void RM10Stamp(char phase,uint32_t frame,uint64_t stamp,uint32_t value);
