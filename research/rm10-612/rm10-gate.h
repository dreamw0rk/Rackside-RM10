/* SPDX-License-Identifier: GPL-2.0 */
#ifndef RM10_DVBM_GATE_H
#define RM10_DVBM_GATE_H
#include <linux/types.h>
#include <linux/ioctl.h>

struct rm10_band {
    __s32 fence_fd;
    __u32 index;
    __u32 height;
};
#define RM10_ARM _IOW('D', 0x71, struct rm10_band)
#define RM10_DONE _IOW('D', 0x72, struct rm10_band)
#ifdef __KERNEL__
struct dma_fence;
void rm10_line(struct dma_fence *fence, u32 index);
void rm10_frame_end(struct dma_fence *fence);
int rm10_admit(u32 geometry);
#endif
#endif
