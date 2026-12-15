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

/* Private one-shot ABI. No addresses, register values or DMA data cross it. */
enum rm10_path {
	RM10_OBSERVE = 1,   /* completed DMA or synthetic, input monitor */
	RM10_TEST = 2,      /* synthetic, hold the source at line 448 */
	RM10_FEED = 3,      /* actual line interrupt and FE, hardware consumer */
	RM10_DIRECT = 4,    /* completed band control, no online registers */
	RM10_PASSIVE = 5,   /* unchanged register settings */
};
struct rm10_online {
	__s32 fd, fence;
	__u32 index, path;
};
struct rm10_meter {
	__u64 start, unblock, finish;
	__u32 irq, isp, ctrl, buffers[4], source[4], errors;
	__u32 starts, sampled, held, variant;
};
#define RM10_BIND _IOW('D', 0x75, struct rm10_online)
#define RM10_METER _IOR('D', 0x76, struct rm10_meter)
#define RM10_END _IOR('D', 0x77, struct rm10_meter)
#define RM10_ADVANCE _IO('D', 0x78)
#define RM10_VARIANT _IOW('D', 0x79, __u32)
#ifdef __KERNEL__
struct dma_buf;
int rm10_check_dma(u32 *token, struct dma_buf *buf, const u32 *pic);
void rm10_run(u32 token, void __iomem *base, u32 y);
void rm10_stop(u32 token, void __iomem *base, u32 irq);
struct dma_fence;
void rm10_line(struct dma_fence *fence, u32 index, void *cookie);
void rm10_frame_end(struct dma_fence *fence);
int rm10_admit(u32 geometry);
#endif
#endif
