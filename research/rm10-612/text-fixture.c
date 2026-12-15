// SPDX-License-Identifier: GPL-2.0
// Encode an artificial desktop on VEPU511. No HDMI or input devices.
#define VE_HEVC_MAX_KBPS 60000
#include "../nv12/stream/venc.c"
#include "../../src/moonlight/test/draw.c"
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

enum { WIDTH = 2304, HEIGHT = 1440, Y_SIZE = WIDTH * HEIGHT };
static uint8_t image[Y_SIZE * 3 / 2], panel[1200 * 780 * 3 / 2], payload[Y_SIZE * 2];

static uint64_t micros(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) exit(7);
    return (uint64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}

int main(void) {
    struct rlimit limit = {0, 0};
    if (!getuid() || setrlimit(RLIMIT_CORE, &limit) || isatty(STDOUT_FILENO)) return 2;
    if (fread(panel, 1, sizeof(panel), stdin) != sizeof(panel)) return 3;
    memset(image, 46, Y_SIZE);
    memset(image + Y_SIZE, 128, Y_SIZE / 2);
    Encoder *enc = ve_create_parts(WIDTH, HEIGHT, 265, 60000, 60, 23);
    if (!enc) return 4;
    int rc = 0;
    for (int i = 0; i < 120; i++) {
        draw(image, panel, i < 90 ? i : 89, WIDTH);
        uint64_t begin = micros();
        int n = ve_frame(enc, image, sizeof(image), payload, sizeof(payload), 0);
        uint32_t duration = micros() - begin;
        if (n < 6 || n > (int)sizeof(payload)) {
            rc = 5;
            break;
        }
        // Little endian length and duration in microseconds on the target.
        if (fwrite(&n, 4, 1, stdout) != 1 || fwrite(&duration, 4, 1, stdout) != 1 ||
            fwrite(payload, 1, n, stdout) != (size_t)n) {
            rc = 6;
            break;
        }
    }
    ve_free(enc);
    return fflush(stdout) ? 6 : rc;
}
