// SPDX-License-Identifier: GPL-2.0
#ifndef RM10_ISP_ADMISSION_H
#define RM10_ISP_ADMISSION_H

#ifdef __KERNEL__
#include <linux/moduleparam.h>
/* Read-only evidence that admission is compiled in. Never a bypass. */
static unsigned int rm10_admission = 1;
module_param(rm10_admission, uint, 0444);
static unsigned int rm10_rearms;
module_param(rm10_rearms, uint, 0444);
static unsigned int rm10_fresh;
module_param(rm10_fresh, uint, 0444);
#endif

/*
 * A retained FIFO follows the last successful
 * completion. A fresh FIFO follows the producer sample taken at attach.
 * The IRQ can advance while the hardware poll sleeps. Validate both IDs
 * after taking the lock again, before writing the consumer frame ID.
 */
static inline int rm10_isp_admit(int retained, unsigned int baseline,
        unsigned int seq, unsigned int previous_id, unsigned int polled_id,
        unsigned int frame_id, unsigned int slot)
{
    if (seq - baseline != 1u || polled_id != frame_id)
        return 0;
    if (retained)
        return frame_id == ((previous_id + 1u) & 255u);
    // Empirical first-slot invariant after resetting this board's FIFO.
    return slot == 0;
}

#endif
