// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

// All times in microseconds on Metal's host clock. One state per renderer.
// The renderer serializes plans. Presented handlers can arrive out of order,
// so the owner protects both operations and assigns its own submission IDs.
typedef struct {
    uint64_t issued, seen, last;
    unsigned period, cost, consistent, slow, cooldown;
} RNPresentHistory;

typedef struct {
    uint64_t id, now, previous, forecast, call;
    unsigned rescue;
} RNPresentPlan;

static inline RNPresentPlan rnPlanPresent(RNPresentHistory *h, uint64_t now) {
    RNPresentPlan p={.id=++h->issued,.now=now};
    // No extrapolation over missing feedback, an unpresented drawable,
    // a clock discontinuity, or a missed cycle.
    if (h->seen+1!=p.id || !h->last || h->consistent<2 ||
        now<h->last || now-h->last>=h->period) return p;
    p.previous=h->last;
    p.forecast=h->last+h->period;
    if (h->cooldown) return p;

    // During a train of long waits at 60 fps, try an earlier opportunity
    // halfway through the measured cadence. This is a hypothesis, not a
    // measurement of the panel refresh rate. Give the GPU a head start.
    uint64_t left=p.forecast-now;
    if (h->slow>=2 && h->period>=16000 && h->period<=17350) {
        uint64_t call=h->last+h->period/2-5900;
        if (call>now+100 && call<=now+2200) {
            p.rescue=1;
            p.call=call;
        }
    } else if (!h->slow) {
        // Preserve most of the recent submit-to-display budget. Only use
        // spare time close to the forecast. Never wait for the next cycle.
        unsigned lead=h->cost*7/8;
        if (lead<2100) lead=2100;
        if (left>lead+100 && left<=lead+650) p.call=p.forecast-lead;
    }
    return p;
}

static inline void rnPresented(RNPresentHistory *h, RNPresentPlan p, uint64_t shown) {
    if (p.id<=h->seen) return;
    if (h->cooldown) --h->cooldown;
    uint64_t dt=shown>h->last ? shown-h->last : 0;
    if (!shown || shown<=p.now || shown-p.now>60000 || (h->last && shown<=h->last)) {
        *h=(RNPresentHistory){.issued=h->issued,.seen=p.id,.cooldown=4};
        return;
    }
    unsigned cost=(unsigned)(shown-p.now);
    if (p.id!=h->seen+1 || !h->last || dt<7500 || dt>21000) {
        h->period=h->consistent=h->slow=0;
        h->cost=cost;
    } else {
        unsigned gap=(unsigned)dt;
        unsigned err=gap>h->period ? gap-h->period : h->period-gap;
        if (!h->period || err>1100) {
            h->period=gap;
            h->consistent=1;
            h->slow=0;
            h->cost=cost;
        } else {
            h->period=(3*h->period+gap+2)/4;
            if (h->consistent<8) ++h->consistent;
            h->cost=(3*h->cost+cost+2)/4;
        }
    }
    if (cost<=10000) h->slow=0;
    else if (h->slow<2) ++h->slow;
    // A failed attempt must not impose a delay on every following frame.
    if (p.call && shown>(p.rescue ? p.previous+(p.forecast-p.previous)/2 : p.forecast)+1200)
        h->cooldown=8;
    h->seen=p.id;
    h->last=shown;
}
