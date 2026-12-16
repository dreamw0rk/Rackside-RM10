// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <limits.h>
#include "isp-admission.h"

int main(void)
{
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
