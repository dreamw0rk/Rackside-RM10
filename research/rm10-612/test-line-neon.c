// SPDX-License-Identifier: GPL-2.0
// AArch64, synthetic NV12, no capture device or MPP required.
#define _GNU_SOURCE
#include <assert.h>
#include <sys/time.h>
#define CHECK assert
enum { W = 2304, H = 1440, UV = W * H, TOP = 448, N = W * TOP * 3 / 2 };
static const unsigned char mark[16] = {0,255,0,255,255,0,255,0,0,0,255,255,0,255,255,0};
#include "line-native.h"

int main(void) {
    static uint8_t full[UV * 3 / 2 + 2], top[N + 2];
    uint8_t *a = top + 1, *b = full + 1;
    for (int i = 0; i < UV * 3 / 2; i++) b[i] = (i * 11 + i / 73) & 255;
    top[0] = top[N + 1] = 11;
    vector_snapshot(a, b, TOP);
    assert(top[0] == 11 && top[N + 1] == 11);
    assert(!memcmp(a, b, W * TOP) && !memcmp(a + W * TOP, b + UV, W * TOP / 2));
    assert(vector_equal(a, b, TOP));
    const int spots[] = {0, 1, 15, 16, 33, 63, 64, 127, W * TOP - 1, W * TOP, N - 1};
    for (size_t i = 0; i < sizeof(spots) / sizeof(*spots); ++i) {
        a[spots[i]] ^= 1;
        assert(!vector_equal(a, b, TOP));
        a[spots[i]] ^= 1;
    }
    b[W * TOP] ^= 1;
    b[UV + W * TOP / 2] ^= 1;
    assert(vector_equal(a, b, TOP));
    memcpy(b + UV + W * (TOP / 2 - 1), mark, sizeof(mark));
    vector_snapshot(a, b, TOP);
    assert(!vector_equal(a, b, TOP));
    memcpy(b + W * 3, mark, sizeof(mark));
    vector_snapshot(a, b, 4);
    assert(!vector_equal(a, b, 4));
    puts("NEON snapshot and marker checks OK");
}
