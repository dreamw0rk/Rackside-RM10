// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <limits.h>
#include "isp-admission.h"

/* RC2.8's first live failure: seq 158, ISP ID 12, CTRL 0x00cb0911,
 * line 20. Even otherwise ideal polling must not start this fresh FIFO.
 * Same slot is legal after a successful sequential frame. */
static void cold_start(void)
{
    unsigned slot = 0x00cb0911u & 3u;
    assert(!rm10_isp_admit(0, 157, 158, 11, 12, 12, slot));
    assert(rm10_isp_admit(1, 157, 158, 11, 12, 12, slot));
    assert(!rm10_isp_admit(1, 156, 158, 11, 12, 12, slot));
    assert(!rm10_isp_admit(0, 158, 159, 11, 12, 13, 0));
    assert(rm10_isp_admit(0, 158, 159, 11, 13, 13, 0));
    assert(rm10_isp_admit(0, UINT_MAX, 0, 255, 0, 0, 0));
    assert(!rm10_isp_admit(0, UINT_MAX, 1, 255, 0, 0, 0));
}

int main(void)
{
    cold_start();
    for (unsigned slot = 0; slot < 4; slot++) {
        for (unsigned frame = 0; frame < 256; frame++) {
            unsigned prev = (frame + 255u) & 255u;
            assert(rm10_isp_admit(1, 10, 11, prev, frame, frame, slot));
            assert(rm10_isp_admit(1, UINT_MAX, 0, prev, frame, frame, slot));
            assert(!rm10_isp_admit(1, 10, 11, frame, frame, frame, slot));
            assert(rm10_isp_admit(0, 10, 11, 0, frame, frame, slot) == (slot == 0));
            for (int keep = 0; keep <= 1; keep++) {
                assert(!rm10_isp_admit(keep, 10, 10, prev, frame, frame, slot));
                assert(!rm10_isp_admit(keep, 10, 12, prev, frame, frame, slot));
                assert(!rm10_isp_admit(keep, 10, 11, prev, prev, frame, slot));
            }
        }
    }
    return 0;
}
