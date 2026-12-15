// SPDX-License-Identifier: GPL-2.0
// cc -std=c11 -Wall -Wextra -Werror test-isp-phase.c -o /tmp/test-isp-phase
#include <assert.h>
#include "isp-phase.h"

int main(void) {
    for(uint64_t age=0; age<21500; ++age)
        assert(isp_rearm_delay(age)==0);
    for(uint64_t age=21500; age<=250000; ++age) {
        assert(isp_must_disconnect(age));
        int wait=isp_rearm_delay(age);
        assert(wait>=0 && wait<16683);
        uint64_t after=age+(unsigned)wait;
        // Crossing the horizon selects disconnected mode after wakeup.
        if(after>250000) {
            assert(isp_rearm_delay(after)<0);
            continue;
        }
        assert(isp_rearm_delay(after)==0);
        assert(after%16683>=8500 && after%16683<=13000);
        // Keep clear of both edges over the supervisor's timing range.
        for(unsigned period=16666; period<=16695; ++period)
            assert(after%period>=8000 && after%period<13500);
    }
    assert(!isp_must_disconnect(21499) && isp_must_disconnect(250001));
    assert(isp_rearm_delay(32481)==9385);
    assert(isp_rearm_delay(34500)==7366);
    assert(isp_rearm_delay(250001)==-1 && isp_rearm_delay(UINT64_MAX)==-1);
    assert(!isp_prefix_allowed(0,1));
    assert(!isp_prefix_allowed(3307,3309));
    assert(isp_prefix_allowed(3309,3310));
    assert(!isp_prefix_allowed(3309,3309));
    assert(!isp_prefix_allowed(3309,3308));
    assert(!isp_prefix_allowed(UINT32_MAX,0));
    return 0;
}
