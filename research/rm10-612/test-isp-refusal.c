// SPDX-License-Identifier: GPL-2.0
// Linux host test. Only a positively observed refusal can trigger recovery.
#include <assert.h>
#include <string.h>
#include "rm10-ids.h"
#include "isp-admission.h"

static struct rm10_ids ids;
static struct rm10_meter meter;
static struct rm10_live live;
static unsigned long fail;

static int mock_ioctl(int fd, unsigned long request, void *out) {
    assert(fd == 42);
    if (request == fail) return -1;
    switch (request) {
    case RM10_IDS: memcpy(out, &ids, sizeof(ids)); break;
    case RM10_LIVE: memcpy(out, &live, sizeof(live)); break;
    case RM10_METER: memcpy(out, &meter, sizeof(meter)); break;
    default: assert(0);
    }
    return 0;
}

#define ioctl mock_ioctl
#include "isp-refusal.h"
#undef ioctl

int main(void) {
    struct rm10_ids result;
    meter.variant = 70;
    assert(!isp_refused_before_start(42, 70, &result));
    // RC2.10.1, last accepted 82112, fresh attach at 82113, retry at
    // 82114. A matching poll ID would still not admit 82116 in slot 1.
    ids.isp = 0xaa27c009u;
    ids.ctrl = 0x00000711u;
    assert((ids.isp & 0x3fff) == 9);
    assert(!rm10_isp_admit(0, 82114, 82116, 0, 39, (ids.isp >> 16) & 255, ids.ctrl & 3));
    assert(isp_refused_before_start(42, 70, &result));
    assert(!isp_refused_before_start(42, 69, &result));
    meter.variant = 69;
    assert(isp_refused_before_start(42, 69, &result));
    assert(!isp_refused_before_start(42, 27, &result));
#define REJECT(field, value) do { \
    (field) = (value); \
    assert(!isp_refused_before_start(42, 69, &result)); \
    (field) = 0; \
} while (0)
    REJECT(fail, RM10_IDS);
    REJECT(fail, RM10_LIVE);
    REJECT(fail, RM10_METER);
    REJECT(ids.armed, 1);
    REJECT(ids.wanted, 1);
    REJECT(ids.actual, 1);
    REJECT(ids.cfg, 0x33);
    REJECT(ids.wm, 1);
    REJECT(ids.final_cfg, 1);
    REJECT(live.sof, 1);
    REJECT(live.launch, 20);
    REJECT(live.slice, 1);
    REJECT(meter.starts, 1);
    REJECT(meter.start, 1);
    REJECT(meter.irq, 1);
    REJECT(meter.held, 1);
    REJECT(meter.unblock, 1);
    REJECT(meter.errors, 1u << 20);
    return 0;
}
