// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

// In the private Mac client only. A single worker owns this clock. After
// idle allow two consecutive positions, then at most 1000 reports/s on
// average. Keep the existing latest-position slot and button boundaries.
enum { RNMousePeriodUS=1000, RNMouseFast=1, RNMouseObserve=2 };
static inline unsigned RNMouseWaitUS(uint64_t next,uint64_t now) {
    if (next<=now || next-now<=RNMousePeriodUS) return 0;
    uint64_t delay=next-now-RNMousePeriodUS;
    return delay>RNMousePeriodUS ? RNMousePeriodUS : (unsigned)delay;
}
static inline uint64_t RNMouseAdvanceUS(uint64_t next,uint64_t now) {
    // Rebase on a millisecond boundary after idle. A late wake must
    // not shift the budget for every subsequent 1000 Hz sample.
    if (next<now || next-now>RNMousePeriodUS) next=now-now%RNMousePeriodUS;
    return next+RNMousePeriodUS;
}
typedef struct {
    unsigned reports,delays;
    uint64_t sumUS,maxUS;
} RNMouseDeliveryStats;
// The UI only switches modes and reads aggregate timings. It never sends
// from the main thread or stores positions, report contents or keys here.
void RNMouseDeliveryMode(bool fast,bool observe);
RNMouseDeliveryStats RNMouseDeliveryTotals(void);

#ifdef RN_MOUSE_DELIVERY_IMPL
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdatomic.h>

static atomic_uint rnDeliveryMode;
static pthread_mutex_t rnDeliveryLock=PTHREAD_MUTEX_INITIALIZER;
static RNMouseDeliveryStats rnDeliveryTotals;
void RNMouseDeliveryMode(bool fast,bool observe) {
    unsigned flags=(fast ? RNMouseFast : 0)|(observe ? RNMouseObserve : 0);
    unsigned mode=atomic_load_explicit(&rnDeliveryMode,memory_order_relaxed);
    if ((mode&3u)==flags) return;
    pthread_mutex_lock(&rnDeliveryLock);
    mode=atomic_load_explicit(&rnDeliveryMode,memory_order_relaxed);
    if ((mode&3u)!=flags) {
        rnDeliveryTotals=(RNMouseDeliveryStats){0};
        atomic_store_explicit(&rnDeliveryMode,((mode+4u)&~3u)|flags,memory_order_release);
    }
    pthread_mutex_unlock(&rnDeliveryLock);
}
RNMouseDeliveryStats RNMouseDeliveryTotals(void) {
    pthread_mutex_lock(&rnDeliveryLock);
    RNMouseDeliveryStats result=rnDeliveryTotals;
    pthread_mutex_unlock(&rnDeliveryLock);
    return result;
}
static void rnMouseSent(unsigned mode,uint64_t when,uint64_t now,bool deferred) {
    if (!(mode&RNMouseObserve) || now<when) return;
    uint64_t interval=now-when;
    pthread_mutex_lock(&rnDeliveryLock);
    if (mode==atomic_load_explicit(&rnDeliveryMode,memory_order_relaxed)) {
        rnDeliveryTotals.reports++;
        rnDeliveryTotals.delays+=deferred;
        rnDeliveryTotals.sumUS+=interval;
        if (interval>rnDeliveryTotals.maxUS) rnDeliveryTotals.maxUS=interval;
    }
    pthread_mutex_unlock(&rnDeliveryLock);
}
static void rnWaitForMouse(unsigned delay,mach_timebase_info_data_t timebase) {
    // No busy spin, no locks. Input can still replace the pending position.
    if (delay && timebase.numer && timebase.denom)
        mach_wait_until(mach_absolute_time()+((uint64_t)delay*1000*timebase.denom)/timebase.numer);
}
#endif
