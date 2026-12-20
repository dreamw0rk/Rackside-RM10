// SPDX-License-Identifier: GPL-2.0
// cc -std=c11 -Wall -Wextra -Werror test-isp-phase.c -o /tmp/test-isp-phase
#include <assert.h>
#include "isp-phase.h"

int main(void) {
    const unsigned period=RM10_PERIOD_US;
    const unsigned late=RM10_LATE_US;
    const unsigned first=RM10_WIDTH==3440?12500u:8500u;
    const unsigned last=RM10_WIDTH==3440?19500u:13000u;
    const unsigned pmin=RM10_WIDTH==3440?24970u:16666u;
    const unsigned pmax=RM10_WIDTH==3440?25030u:16695u;
    const unsigned lo=RM10_WIDTH==3440?12000u:8000u;
    const unsigned hi=RM10_WIDTH==3440?20000u:13500u;
    for(uint64_t age=0; age<late; ++age)
        assert(isp_rearm_delay(age)==0);
    for(uint64_t age=late; age<=250000; ++age) {
        assert(isp_must_disconnect(age));
        int wait=isp_rearm_delay(age);
        assert(wait>=0 && (unsigned)wait<period);
        uint64_t after=age+(unsigned)wait;
        // Crossing the horizon selects disconnected mode after wakeup.
        if(after>250000) {
            assert(isp_rearm_delay(after)<0);
            continue;
        }
        assert(isp_rearm_delay(after)==0);
        assert(after%period>=first && after%period<=last);
        // Keep clear of both edges over the supervisor's timing range.
        for(unsigned p=pmin; p<=pmax; ++p)
            assert(after%p>=lo && after%p<hi);
    }
    assert(!isp_must_disconnect(late-1) && isp_must_disconnect(250001));
    if(RM10_WIDTH==3440) {
        assert(isp_rearm_delay(30000)==7500);
        assert(isp_rearm_delay(45000)==17500);
    } else {
        assert(isp_rearm_delay(32481)==9385);
        assert(isp_rearm_delay(34500)==7366);
    }
    assert(isp_rearm_delay(250001)==-1 && isp_rearm_delay(UINT64_MAX)==-1);
    assert(!isp_prefix_allowed(0,1));
    assert(!isp_prefix_allowed(3307,3309));
    assert(isp_prefix_allowed(3309,3310));
    assert(!isp_prefix_allowed(3309,3309));
    assert(!isp_prefix_allowed(3309,3308));
    assert(!isp_prefix_allowed(UINT32_MAX,0));
    return 0;
}
