// SPDX-License-Identifier: GPL-2.0
#ifndef RM10_ISP_ADMISSION_H
#define RM10_ISP_ADMISSION_H

/*
 * Only the 2304x1440 lab path. A retained FIFO follows the last successful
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
