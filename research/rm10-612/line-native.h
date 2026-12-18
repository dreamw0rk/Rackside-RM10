// SPDX-License-Identifier: GPL-2.0
// Lab-only AArch64 routines for the private, fenced NV12 snapshot.
#pragma once
#include <arm_neon.h>
#include "../../src/moonlight/direct-au.h"

_Static_assert(W % 16 == 0, "whole vector groups per row");

static __attribute__((noinline)) void vector_copy(uint8_t *restrict dst,
                                                 const uint8_t *restrict src, size_t n) {
    size_t i = 0;
    for (; i+128 <= n; i += 128) {
        uint8x16x4_t a = vld1q_u8_x4(src + i);
        uint8x16x4_t b = vld1q_u8_x4(src + i + 64);
        vst1q_u8_x4(dst + i, a);
        vst1q_u8_x4(dst + i + 64, b);
    }
    if (i < n) memcpy(dst+i,src+i,n-i);
}

static void vector_snapshot(uint8_t *dst, const uint8_t *src, int h) {
    vector_copy(dst, src, W * h);
    vector_copy(dst + W * h, src + UV, W * h / 2);
}

// Exact comparison, no downsampling or hashes. Fold the stale-line test into
// the same pass as validation. A matching marker must reject even equal rows.
static __attribute__((noinline)) int vector_equal(const uint8_t *a, const uint8_t *b, int h) {
    uint8x16_t x0 = vdupq_n_u8(0), x1 = x0, x2 = x0, x3 = x0;
    uint8x16_t marker = vld1q_u8(mark);
    for (int row = 0; row < h + h / 2; row++) {
        if (row == h)
            b += UV - W * h;
        if (vminvq_u8(vceqq_u8(vld1q_u8(a), marker)))
            return 0;
        for (int i = 0; i+64 <= W; i += 64) {
            uint8x16x4_t s = vld1q_u8_x4(a + i), d = vld1q_u8_x4(b + i);
            x0 = vorrq_u8(x0, veorq_u8(s.val[0], d.val[0]));
            x1 = vorrq_u8(x1, veorq_u8(s.val[1], d.val[1]));
            x2 = vorrq_u8(x2, veorq_u8(s.val[2], d.val[2]));
            x3 = vorrq_u8(x3, veorq_u8(s.val[3], d.val[3]));
        }
        if (W%64 && memcmp(a+W-W%64,b+W-W%64,W%64)) return 0;
        a += W;
        b += W;
    }
    return !vmaxvq_u8(vorrq_u8(vorrq_u8(x0, x1), vorrq_u8(x2, x3)));
}

// Only connect after the authenticated native server has atomically published
// its session lease. No fd or frame data is relayed by the lab launcher.
static int native_connect(void) {
    for (unsigned i = 0; i < 1600; ++i) {
        struct stat st;
        if (au_recent(&st)) {
            AuLink link = {.enabled=1,.fd=-1};
            int key = 0;
            au_begin(&link, st.st_ino, &key, 0, W, H);
            if (link.fd >= 0) {
                int flags = fcntl(link.fd, F_GETFL);
                struct timeval tv = {.tv_usec=40000};
                CHECK(flags>=0 && !fcntl(link.fd, F_SETFL, flags & ~O_NONBLOCK));
                CHECK(!setsockopt(link.fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)));
                return link.fd;
            }
        }
        usleep(10000);
    }
    CHECK(!"No authenticated Moonlight client");
    return -1;
}
