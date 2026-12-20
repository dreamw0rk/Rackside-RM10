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
#define READ_ONCE(v) (v)
#define EXPORT_SYMBOL_GPL(sym)
#define ns_to_ktime(ns) ((int64_t)(ns))
#ifndef ETIME
#define ETIME 62
#endif
#define readl(addr) (*(volatile u32 *)(addr))
#ifdef REPLAY_SOF_WAIT
static u64 last_timeout_us;
static bool attempt_sampled;
#endif
static void sample(u64 timeout_us);
// One observed state per attempt. A line outside the poll condition
// remains out of range for the rest of this attempt.
#define readl_poll_timeout(addr, dst, ready, delay, us) ({ \
    u64 until = now_ns + (us) * 1000; \
    sample(us); (dst) = readl(addr); \
    int rc = (ready) ? 0 : -ETIMEDOUT; \
    if (rc && now_ns < until) now_ns = until; \
    rc; })
#ifdef REPLAY_SOF_WAIT
#define wait_event_hrtimeout(wq, cond, timeout_ktime) ({ \
    (void)(wq); \
    u64 _us = (u64)(timeout_ktime) / 1000u; \
    last_timeout_us = _us; \
    attempt_sampled = false; \
    int _rc = 0; \
    if (!(cond)) { \
        attempt_sampled = true; \
        sample(_us); \
        _rc = (cond) ? 0 : -ETIME; \
    } \
    _rc; })
#define readl_poll_timeout_atomic(addr, dst, ready, delay, us) ({ \
    assert((delay) == 15 && (us) > 0 && (us) <= 1200); \
    (dst) = readl(addr); \
    int _rc = (ready) ? 0 : -ETIMEDOUT; \
    if (_rc) now_ns += (us) * 1000u; \
    _rc; })
#endif
static unsigned rm10_fresh, rm10_rearms;
static u64 now_ns;
static struct {
    u32 generation, path, variant, width, height, retained_seq, retained_id;
    bool retained, last;
    void *buf, *regs;
    struct rm10_ids { u32 isp, ctrl, slot, armed, actual, cfg, wm, wanted, final_id, final_cfg, final_wm; } ids;
    struct { u64 finish; u32 irq, errors, starts, isp, ctrl; } meter;
    struct { u64 sof; u32 seq, frame, launch, cfg, slot, actual, final, irq_ctrl; } live;
} online;
static struct { u64 sof; u32 seq; void *cookie; } producer;
#ifdef REPLAY_SOF_WAIT
static int rm10_sof_wq;
static inline bool uses_wm(void) { return false; }
static inline void sample_locked(void) {}
#endif
static void writel(u32 value, void *address);
#include "gate.inc"
#ifdef REPLAY_SOF_WAIT
#include "stop.inc"
#endif
static u32 mmio[0x5200 / sizeof(u32)];
#define REG(off) mmio[(off) / sizeof(u32)]
static unsigned slots[3], polls, writes, first_write, lines[3], skipped[3];
static u64 response_ns[3], budgets[3], sof_age_ns[3], first_ns;
static u32 test_width = 2304;
static u32 initial_isp = 11u << 16, first_sample;

static void writel(u32 value, void *address)
{
    if (address == &REG(V511_ENC_ID) && value && writes++ == 0)
        first_write = polls;
    *(u32 *)address = value;
}

static void sample(u64 timeout_us)
{
    assert(polls < 3 && timeout_us && timeout_us <= (online.width == 3440 ? 58000u : 41000u));
    unsigned i = polls++;
    unsigned frame = 12 + i;
    budgets[i] = timeout_us;
    if (slots[i] == 4) {
        now_ns += timeout_us * 1000;
        REG(V511_ISP) = 0;
        return;
    }
    if (slots[i] == 5) {
        producer.cookie = NULL;
        return;
    }
    now_ns += response_ns[i];
    producer.sof = now_ns - (sof_age_ns[i] ? sof_age_ns[i] : 200000);
    producer.seq += 1 + skipped[i];
    REG(V511_ISP) = BIT(27) | (frame << 16) | (lines[i] ? lines[i] : 20);
    if (!i && first_sample) {
        REG(V511_ISP) = first_sample;
        frame = (u8)(first_sample >> 16);
    }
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
    REG(V511_ISP) = initial_isp;
    slots[0] = first;
    slots[1] = next;
    response_ns[0] = first_ns ? first_ns : (test_width == 3440 ? 25000000 : 16683000);
    response_ns[1] = second_ns;
    polls = writes = first_write = rm10_fresh = rm10_rearms = 0;
    return rm10_arm_ids(0, mmio, 0x10000000);
}

#ifndef REPLAY_RC28
static void check_late_observations(void)
{
    // The board logged two -110 polls but no line samples. Model the
    // specific case where the first available lines are already too late.
    first_ns = 5000000;
    lines[0] = lines[1] = 101;
    response_ns[2] = 16683000;
#ifdef REPLAY_RC2101
    assert(!run(0, 0, 16683000, false));
    assert(polls == 2 && !writes);
#else
    assert(run(0, 0, 16683000, false));
    assert(polls == 3 && first_write == 3 && writes == 1 && rm10_rearms == 2);
    assert(online.live.seq == 160 && online.live.launch == 20);
    assert(now_ns < 1041000000 && budgets[2] < 20000);
    // Two late samples never justify accepting a third late sample.
    lines[2] = 89;
    assert(!run(0, 0, 16683000, false));
    assert(polls == 3 && !writes && !REG(V511_DVBM));
    lines[2] = 0;
    // No extra retry on an unqualified slot or producer sequence jump.
    assert(!run(0, 1, 16683000, false) && polls == 2 && !writes);
    skipped[1] = 1;
    assert(!run(0, 0, 16683000, false) && polls == 2 && !writes);
    skipped[1] = 0;
    response_ns[2] = 21000000;
    assert(!run(0, 0, 16683000, false) && polls == 3 && !writes);
    lines[1] = 0;
    assert(run(0, 0, 16683000, false) && polls == 2 && first_write == 2);
    lines[0] = 88;
    assert(run(0, 0, 16683000, false) && polls == 1);
#endif
    lines[0] = lines[1] = 0;
    first_ns = 0;
}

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

#ifdef REPLAY_SOF_WAIT
static void check_same_id_after_reset(void)
{
    // RC2.10.2, forced mode 70. The IRQ advanced but the observed
    // hardware ID was already present in the initial register sample.
    const u32 observations[][2] = {
        {0xa00a0000, 0xaa0a4071},
        {0xa00a0000, 0xaa0a406d},
        {0xa00b8000, 0xaa0bc06f},
        {0xa00b8000, 0xaa0bc010}, // Synthetic in-window line, still the same ID.
    };
    for (unsigned i = 0; i < sizeof(observations) / sizeof(observations[0]); i++) {
        initial_isp = observations[i][0];
        first_sample = observations[i][1];
        assert(run(0, 0, 16683000, false));
        assert(first_write == 2 && writes == 1 && rm10_rearms == 1);
        assert(online.live.seq == 159 && online.live.slot == 0);
        assert(!run(0, 1, 16683000, false) && !writes);
    }
    initial_isp = 11u << 16;
    first_sample = 0;
}

static void check_sof_wait_and_retain(void)
{
    // 1. ISP stop (producer.cookie == NULL) aborts immediately without retrying.
    assert(!run(5, 0, 0, false));
    assert(polls == 1 && !writes && !rm10_rearms && !REG(V511_DVBM));

    // 2. Attached continuous job with already-arrived next SOF skips sleep
    //    and launches immediately on matching expected_id = (retained_id + 1).
    memset(mmio, 0, sizeof(mmio));
    memset(&online, 0, sizeof(online));
    now_ns = 1000000000;
    producer.seq = 158;
    online.retained_seq = 157;
    online.retained_id = 11;
    producer.cookie = online.buf = mmio;
    online.path = RM10_OBSERVE;
    online.variant = 69;
    online.retained = true;
    online.width = 2304;
    online.height = 1440;
    REG(V511_DVBM) = 0x33;
    REG(V511_ISP) = BIT(27) | (12u << 16) | 24;
    REG(V511_CTRL) = 0x00cb0911;
    REG(V511_BUFFER + 1 * 8) = BIT(30) | (12u << 16);
    producer.sof = now_ns - 200000;
    slots[0] = 1;
    response_ns[0] = 0;
    polls = writes = first_write = rm10_fresh = rm10_rearms = 0;
    // Wait condition is already satisfied, so poll must succeed without advancing seq.
    attempt_sampled = true;
    assert(rm10_arm_ids(0, mmio, 0x10000000));
    assert(polls == 0 && writes == 1 && !rm10_fresh && !rm10_rearms);
    assert(online.live.seq == 158 && online.live.frame == 12 && online.live.slot == 1);

    // 3. rm10_stop retains FIFO after clean mode-70 job, clears on last or error.
    memset(mmio, 0, sizeof(mmio));
    memset(&online, 0, sizeof(online));
    online.path = RM10_OBSERVE;
    online.variant = 70;
    online.width = 2304;
    online.height = 1440;
    producer.cookie = online.buf = mmio;
    online.regs = mmio;
    online.meter.starts = 1;
    online.live.sof = 1000;
    online.live.seq = 200;
    online.live.frame = 255;
    REG(V511_DVBM) = 0x33;
    rm10_stop(0, mmio, 1);
    assert(online.retained && online.retained_seq == 200 && online.retained_id == 255);
    assert(REG(V511_DVBM) == 0x33 && !online.regs);

    // A normal job immediately after a clean reset can use the next SOF
    // even at hardware ID wrap. It must not consume a second fresh slot.
    online.variant = 69;
    producer.seq = 201;
    producer.sof = now_ns - 200000;
    REG(V511_ISP) = BIT(27) | 21;
    REG(V511_CTRL) = 0x00cb0911;
    REG(V511_BUFFER + 8) = BIT(30);
    writes = 0;
    assert(rm10_arm_ids(0, mmio, 0x10000000));
    assert(online.live.seq == 201 && !online.live.frame && online.live.slot == 1);
    assert(!polls && writes == 1 && !rm10_fresh && !rm10_rearms);

    online.variant = 70;
    online.regs = mmio;
    online.last = true;
    rm10_stop(0, mmio, 1);
    assert(!online.retained && REG(V511_DVBM) == 0);

    online.regs = mmio;
    online.last = false;
    REG(V511_ST) = BIT(20);
    REG(V511_DVBM) = 0x33;
    rm10_stop(0, mmio, 1);
    assert(!online.retained && REG(V511_DVBM) == 0);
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
    check_late_observations();
#ifdef REPLAY_SOF_WAIT
    check_sof_wait_and_retain();
    check_same_id_after_reset();
#endif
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
