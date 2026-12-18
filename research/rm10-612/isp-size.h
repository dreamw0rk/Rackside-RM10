// SPDX-License-Identifier: GPL-2.0
#pragma once
#ifndef RM10_WIDTH
#define RM10_WIDTH 2304
#define RM10_HEIGHT 1440
#endif
_Static_assert((RM10_WIDTH==1920 && (RM10_HEIGHT==1080 || RM10_HEIGHT==1200)) ||
               (RM10_HEIGHT==1440 && (RM10_WIDTH==2304 || RM10_WIDTH==2560 ||
                                      RM10_WIDTH==3440)), "unknown HDMI profile");
