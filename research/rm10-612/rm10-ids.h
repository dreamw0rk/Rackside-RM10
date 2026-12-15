/* SPDX-License-Identifier: GPL-2.0 */
#ifndef RM10_IDS_H
#define RM10_IDS_H
#include "rm10-online.h"
/* Launch readback and signal samples. No DMA addresses. */
struct rm10_ids {
	__u32 armed, isp, slot, ctrl, wanted, actual, cfg, wm;
	__u32 final_id, final_cfg, final_wm;
};
struct rm10_progress {
	struct rm10_meter meter;
	__u32 vsp0, vsp1, vsp2, entropy;
};
#define RM10_PROGRESS _IOR('D', 0x7b, struct rm10_progress)
#define RM10_IDS _IOR('D', 0x7a, struct rm10_ids)
struct rm10_live {
	__u64 sof, fe;
	__u32 seq, frame, launch, cfg, actual, final, irq_ctrl;
	__u32 slot;
	__u64 slice;
	__u32 mid_isp, mid_src;
};
#define RM10_LIVE _IOR('D', 0x7c, struct rm10_live)
#endif
