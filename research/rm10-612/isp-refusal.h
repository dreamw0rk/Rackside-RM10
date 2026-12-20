// SPDX-License-Identifier: GPL-2.0
#pragma once
#include "rm10-ids.h"

// The driver clears all three snapshots on BIND. An untouched job, a
// partially published frame or any actual launch is not a refusal to start.
// Only the worker owning the gate may read these snapshots before exit.
static inline int isp_refused_before_start(int fd, unsigned mode,
                                           struct rm10_ids *ids) {
    struct rm10_live live = {0};
    struct rm10_meter meter = {0};
    if ((mode != 69 && mode != 70) || ioctl(fd, RM10_IDS, ids) ||
        !ids->isp || ids->armed || ids->wanted || ids->actual || ids->cfg ||
        ids->wm || ids->final_id || ids->final_cfg || ids->final_wm)
        return 0;
    if (ioctl(fd, RM10_LIVE, &live) || live.sof || live.fe || live.launch || live.slice)
        return 0;
    return !ioctl(fd, RM10_METER, &meter) && meter.variant == mode &&
        !meter.starts && !meter.start && !meter.finish && !meter.irq &&
        !meter.errors && !meter.held && !meter.unblock;
}
