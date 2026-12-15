// SPDX-License-Identifier: GPL-2.0
// Synthetic inter-prediction fixture only. Never opens a capture device.
#define VE_HEVC_MAX_KBPS 60000
#define VE_LAB_INTER 1
#define LAB_RATE 60000
#define LAB_GOP 60
#include "line-common.h"
enum { TOP = 448 };
static void emit(const uint8_t *data, int n) {
    CHECK(n > 0 && fwrite(&n, 4, 1, stdout) == 1 && fwrite(data, n, 1, stdout) == 1);
}
static unsigned noise(unsigned x, unsigned y) {
    unsigned v = x * 3039177861u + y * 2654435769u;
    v ^= v >> 16;
    v *= 0x7feb352du;
    return (v ^ (v >> 16)) >> 24;
}
static void pattern(uint8_t *p, int idx, int test) {
    int dy = test == 0   ? 0
             : test == 1 ? 7 * idx
             : test == 2 ? -13 * idx
             : test == 3 ? 42 * idx
                         : (idx % 2) * 31;
    if (test >= 6) {
        static const int step[] = {161, -161, 192, 239};
        dy = idx * step[test - 6];
    }
    for (int y = 0; y < H * 3 / 2; y++)
        for (int x = 0; x < W; x++) {
            int sy = (y < H ? y : 2 * (y - H)) + 2048 + dy, sx = x + (test == 4 ? idx * 17 : 0);
            unsigned t = noise(sx / 16, sy / 17);
            if (test == 4)
                t = noise(sx / 3, sy / 2);
            if (test == 5) {
                int dx = x - 180 - (idx * 23) % 1012,
                    dy0 = (y < H ? y : 2 * (y - H)) - 24 - abs(idx % 48 - 24) * 24;
                t = 38;
                if (dx >= 0 && dx < 960 && dy0 >= 0 && dy0 < 408) {
                    t = dy0 < 40
                            ? 78
                            : (dx % 13 < 9 && dy0 % 24 < 16 && noise(dx / 13, dy0 / 24) > 86 ? 16
                                                                                             : 204);
                    if (y >= H)
                        t = dy0 < 40 ? 133 : 52;
                }
            }
            p[W * y + x] = y < H ? 16 + (t % 210) : 40 + ((t + (x % 2) * 71) % 176);
        }
}
static void edge(Encoder *v, unsigned y, unsigned height) {
    if (!height)
        return;
    v->region = (MppEncROIRegion){
        .x = 0, .y = y, .w = W, .h = height, .intra = 1, .quality = 0, .abs_qp_en = 0};
    v->roi = (MppEncROICfg){.number = 1, .regions = &v->region};
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "selftest") && getuid() != 0) {
        verify_crop(TOP);
        return 0;
    }
    CHECK(getuid() != 0 && argc == 4);
    int test = number(argv[1]), guard = number(argv[2]), count = number(argv[3]);
    CHECK(guard <= 256 && guard % 32 == 0 && test <= 9 && count > 0 && count <= 128);
    Encoder *a = ve_create(W, TOP, 265, TOP * LAB_RATE / H, LAB_GOP), *b = cropped(TOP);
    CHECK(a && b);
    edge(a, TOP - guard, guard);
    edge(b, 0, guard);
    MppBuffer whole = NULL;
    CHECK(!mpp_buffer_get(b->group, &whole, FULL));
    uint8_t *dst = mpp_buffer_get_ptr(whole);
    uint8_t *tmp = malloc(FULL), *oa = malloc(FULL), *ob = malloc(FULL);
    CHECK(dst && tmp && oa && ob);
    for (int i = 0; i < count; i++) {
        CHECK(!mpp_buffer_sync_begin(whole));
        pattern(dst, i, test);
        snapshot(tmp, dst, 0, TOP);
        CHECK(!mpp_buffer_sync_end(whole));
        int na = ve_frame(a, tmp, W * TOP * 3 / 2, oa, FULL, 0), imported = 0;
        int nb = ve_frame_dma(b, NULL, FULL, ob, FULL, 0, mpp_buffer_get_fd(whole), &imported);
        CHECK(na > 0 && nb > 0 && imported);
        emit(oa, na);
        emit(ob, nb);
    }
    mpp_buffer_put(whole);
    ve_free(a);
    ve_free(b);
    free(tmp);
    free(oa);
    free(ob);
    return 0;
}
