// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import "../Native.h"

// Main thread only. Coordinates refer to original HDMI pixels, not AppKit
// points, screen scale or the MetalFX target. No global event synthesis.
@interface Screen (PrizmaAgentInput)
- (BOOL)agentNeutral;
- (BOOL)agentMoveX:(int)x y:(int)y;
- (BOOL)agentButton:(int)button down:(BOOL)down;
- (BOOL)agentWheel:(int)steps;
@end
