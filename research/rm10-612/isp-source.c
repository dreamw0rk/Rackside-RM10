// SPDX-License-Identifier: GPL-2.0
// Drive the physical ISP35 main path without mapping or dequeuing video.
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "isp-size.h"
#define W RM10_WIDTH
#define H RM10_HEIGHT
#include "isp-wrap.h"

int main(int argc, char **argv) {
    struct utsname os;
    struct rlimit limit = {0, 0};
    if (argc != 2 || !getuid() || setrlimit(RLIMIT_CORE, &limit) ||
        uname(&os) || strcmp(os.release, "6.12.69-rm10-slice1"))
        return 2;
    int dma;
    int fd=start_wrap(argv[1],&dma);
    close(dma);
    puts("ready");
    fflush(stdout);
    // EOF, an explicit stop, or a watchdog stops the test.
    struct pollfd ctl = {.fd = STDIN_FILENO, .events = POLLIN};
    int result = poll(&ctl, 1, 25000);
    stop_wrap(fd);
    return result > 0 ? 0 : 7;
}
