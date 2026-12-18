// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

// One consumer (the session timer), one Moonlight video receive thread.
// Count pre-FEC frame starts, not RTP sequence jumps: unused parity packets
// are normally discarded by the old-frame filter before authentication.
typedef struct { unsigned packets, bytes, frames; } RNTraffic;
RNTraffic RNTakeTraffic(void);
#ifdef RN_RTP_IMPL
#include <stdatomic.h>
static atomic_uint rnPackets,rnBytes,rnFrames;
static uint32_t rnNewest;
static int rnSeen;
static void rnResetTraffic(void) {
    rnSeen=0;
    atomic_store(&rnPackets,0);
    atomic_store(&rnBytes,0);
    atomic_store(&rnFrames,0);
}
static void rnReceiveRTP(uint32_t frame,unsigned bytes) {
    atomic_fetch_add_explicit(&rnPackets,1,memory_order_relaxed);
    atomic_fetch_add_explicit(&rnBytes,bytes,memory_order_relaxed);
    if (!rnSeen || (int32_t)(frame-rnNewest)>0) {
        rnNewest=frame;
        rnSeen=1;
        atomic_fetch_add_explicit(&rnFrames,1,memory_order_relaxed);
    }
}
RNTraffic RNTakeTraffic(void) {
    return (RNTraffic){atomic_exchange(&rnPackets,0),atomic_exchange(&rnBytes,0),atomic_exchange(&rnFrames,0)};
}
#endif
