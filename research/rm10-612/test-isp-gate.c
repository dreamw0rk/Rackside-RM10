// SPDX-License-Identifier: GPL-2.0
// Mock the ISP polls, not the admission or re-arm decisions.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "isp-admission.h"

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#define BIT(n) (1u << (n))
#define GENMASK(h,l) ((~0u >> (31-(h))) & (~0u << (l)))
#define DIV_ROUND_UP_ULL(a,b) (((a) + (b) - 1) / (b))
#define __iomem
#define RM10_OBSERVE 1
#define spin_lock_irqsave(lock, flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(flags))
#define pr_info_ratelimited(...) ((void)0)
#define pr_warn_ratelimited(...) ((void)0)
#define udelay(us) (now_ns += 1000u * (us))
#define ktime_get_ns() now_ns
#define readl(addr) (*(volatile u32 *)(addr))
#define readl_poll_timeout(addr, dst, ready, delay, us) \
    (sample(us), (dst) = readl(addr), (ready) ? 0 : -ETIMEDOUT)
static unsigned rm10_fresh, rm10_rearms;
static u64 now_ns;
static struct {
    u32 generation, path, variant, width, height, retained_seq, retained_id;
    bool retained;
    void *buf, *regs;
    struct rm10_ids { u32 isp, ctrl, slot, armed, actual, cfg, wm, wanted; } ids;
    struct { u64 sof; u32 seq, frame, launch, cfg, slot, actual; } live;
} online;
static struct { u64 sof; u32 seq; void *cookie; } producer;
static void sample(u64 timeout_us);
static void writel(u32 value, void *address);
#include "gate.inc"
static u32 mmio[0x5200 / sizeof(u32)];
#define REG(off) mmio[(off) / sizeof(u32)]
static unsigned slots[2], polls, writes, first_write;
static u64 response_ns[2], budgets[2], sof_age_ns[2];
static u32 test_width = 2304;

static void writel(u32 value, void *address)
{
    if (address == &REG(V511_ENC_ID) && value && writes++ == 0)
        first_write = polls;
    *(u32 *)address = value;
}

static void sample(u64 timeout_us)
{
    assert(polls < 2 && timeout_us && timeout_us <= (online.width == 3440 ? 58000u : 41000u));
    unsigned i = polls++;
    unsigned frame = 12 + i;
    budgets[i] = timeout_us;
    if (slots[i] == 4) {
        now_ns += timeout_us * 1000;
        REG(V511_ISP) = 0;
        return;
    }
    now_ns += response_ns[i];
    producer.sof = now_ns - (sof_age_ns[i] ? sof_age_ns[i] : 200000);
    producer.seq++;
    REG(V511_ISP) = BIT(27) | (frame << 16) | 20;
    REG(V511_CTRL) = 0x00cb0910 | slots[i];
    REG(V511_BUFFER + slots[i] * 8) = BIT(30) | (frame << 16);
}

static bool run(unsigned first, unsigned next, u64 second_ns, bool retained)
{
    memset(mmio, 0, sizeof(mmio));
    memset(&online, 0, sizeof(online));
    now_ns = 1000000000;
    producer.seq = online.retained_seq = 157;
    producer.cookie = online.buf = mmio;
    online.path = RM10_OBSERVE;
    online.variant = retained ? 69 : 70;
    online.retained = retained;
    online.retained_id = 11;
    online.width = test_width;
    online.height = 1440;
    REG(V511_DVBM) = retained ? 0x33 : 0;
    REG(V511_ISP) = 11u << 16;
    slots[0] = first;
    slots[1] = next;
    response_ns[0] = test_width == 3440 ? 25000000 : 16683000;
    response_ns[1] = second_ns;
    polls = writes = first_write = rm10_fresh = rm10_rearms = 0;
    return rm10_arm_ids(0, mmio, 0x10000000);
}

#ifndef REPLAY_RC28
enum { TASK_STATE_DONE, TASK_STATE_TIMEOUT };
struct mpp_task { unsigned long state; };
union rkvenc2_slice_len_info { u32 val; struct { u32 length:31, last:1; }; };
struct rkvenc_task { struct mpp_task mpp_task; u32 rm10_token, slice_info; };
#define test_bit(bit, ptr) (*(ptr) & BIT(bit))
#define kfifo_out(q, out, count) (*(q) ? ((out)->val = *(q), *(q) = 0, 1) : 0)
#include "next-slice.inc"

static void check_slice(void)
{
    struct rkvenc_task enc = { .rm10_token = 1 };
    union rkvenc2_slice_len_info info = { .val = UINT32_MAX };
    for (unsigned state = 0; state < 3; ++state) {
        enc.mpp_task.state = state;
        assert(!rm10_next_slice(&enc, &info));
    }
    enc.mpp_task.state = BIT(TASK_STATE_TIMEOUT) | BIT(TASK_STATE_DONE);
    enc.rm10_token = 0;
    assert(!rm10_next_slice(&enc, &info));
    enc.rm10_token = 1;
    enc.slice_info = 147;
    assert(rm10_next_slice(&enc, &info) && info.val == 147);
    assert(rm10_next_slice(&enc, &info) && info.last && !info.length);
}
#endif

int main(void)
{
#ifdef REPLAY_RC28
    // Reproduce the previous decision, with identical synthetic inputs.
    assert(run(1, 0, 16683000, false));
    assert(first_write == 1 && polls == 1 && online.live.seq == 158);
    assert(online.live.frame == 12 && online.live.slot == 1);
    puts("RC2.8 accepts the first observation in slot 1");
#else
    check_slice();
    assert(run(4, 0, 16683000, false));
    assert(budgets[0] == 20500 && budgets[1] <= 20500 && first_write == 2);
    assert(!run(4, 4, 0, false));
    assert(!writes && polls == 2 && !REG(V511_DVBM));
    assert(run(0, 0, 0, false));
    assert(first_write == 1 && polls == 1 && rm10_fresh == 1 && !rm10_rearms);
    assert(run(1, 0, 16683000, false));
    assert(writes == 1 && first_write == 2 && online.live.frame == 13);
    assert(online.live.seq == 159 && online.live.slot == 0);
    assert(rm10_rearms == 1 && rm10_fresh == 2 && budgets[1] < 25000);
    assert(!run(1, 1, 16683000, false));
    assert(polls == 2 && !writes && !REG(V511_DVBM) && !REG(V511_ENC_ID));
    assert(!run(1, 0, 25000000, false));
    assert(polls == 2 && !writes && !REG(V511_DVBM));
    assert(run(1, 0, 0, true));
    assert(first_write == 1 && online.live.slot == 1 && !rm10_fresh);
    sof_age_ns[0] = 9000000;
    assert(!run(0, 0, 0, false));
    test_width = 3440;
    sof_age_ns[0] = 9000000;
    assert(run(0, 0, 0, false));
    assert(budgets[0] == 29500);
    sof_age_ns[0] = sof_age_ns[1] = 0;
    assert(run(1, 0, 25000000, false));
    assert(budgets[0] == 29500 && polls == 2 && first_write == 2 && online.live.slot == 0);
    test_width = 2304;
    puts("OK: fresh, rearm, refusal, deadline, retained, ISP stall, MPP timeout, 3440x1440");
#endif
}
