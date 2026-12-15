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

struct rkisp_wrap_info { int width, height; };
#define SET_WRAP _IOW('V', BASE_VIDIOC_PRIVATE + 108, struct rkisp_wrap_info)
#define GET_WRAP _IOR('V', BASE_VIDIOC_PRIVATE + 107, struct rkisp_wrap_info)
#define W 2304
#define H 1440

static void fail(const char *name) {
    perror(name);
    exit(1);
}
#define CALL(cmd, obj) do { if (ioctl(fd, cmd, &(obj)) < 0) fail(#cmd); } while (0)

int main(int argc, char **argv) {
    struct utsname os;
    struct rlimit limit = {0, 0};
    if (argc != 2 || !getuid() || setrlimit(RLIMIT_CORE, &limit) ||
        uname(&os) || strcmp(os.release, "6.12.69-rm10-slice1"))
        return 2;
    int fd = open(argv[1], O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) fail("open mainpath");
    struct v4l2_capability cap = {0};
    CALL(VIDIOC_QUERYCAP, cap);
    if (!strstr((char *)cap.card, "mainpath") ||
        !(cap.device_caps & V4L2_CAP_VIDEO_CAPTURE_MPLANE)) {
        fprintf(stderr, "unexpected mainpath card %.32s\n", cap.card);
        return 3;
    }
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    struct rkisp_wrap_info wrap = {W, H}, actual = {0};
    CALL(SET_WRAP, wrap);
    CALL(GET_WRAP, actual);
    if (actual.width != W || actual.height != H) return 4;
    struct v4l2_format fmt = {.type = type};
    struct v4l2_pix_format_mplane *p = &fmt.fmt.pix_mp;
    p->width = W;
    p->height = H;
    p->field = V4L2_FIELD_NONE;
    p->pixelformat = V4L2_PIX_FMT_NV12;
    CALL(VIDIOC_S_FMT, fmt);
    fprintf(stderr, "ISP %ux%u planes=%u stride=%u bytes=%u\n",
            p->width, p->height, p->num_planes,
            p->plane_fmt[0].bytesperline, p->plane_fmt[0].sizeimage);
    if (p->width != W || p->height != H || p->num_planes != 1 ||
        p->pixelformat != V4L2_PIX_FMT_NV12 ||
        p->plane_fmt[0].bytesperline != W ||
        p->plane_fmt[0].sizeimage != W * H * 3 / 2)
        return 5;
    struct v4l2_requestbuffers req = {
        .type = type, .memory = V4L2_MEMORY_MMAP, .count = 3,
    };
    CALL(VIDIOC_REQBUFS, req);
    if (req.count < 2 || req.count > 8) return 6;
    for (unsigned i = 0; i < req.count; i++) {
        struct v4l2_plane plane = {0};
        struct v4l2_buffer buf = {
            .index = i, .type = type, .memory = req.memory,
            .length = 1, .m.planes = &plane,
        };
        CALL(VIDIOC_QUERYBUF, buf);
        CALL(VIDIOC_QBUF, buf);
    }
    CALL(VIDIOC_STREAMON, type);
    // Check export and extent only. No consumer may read an unfinished frame.
    int dma = -1;
    CALL(_IOR('R', 0xe6, int), dma);
    off_t bytes = lseek(dma, 0, SEEK_END);
    if (bytes < W * H * 3 / 2 || bytes > W * H * 3 / 2 + 65536)
        return 8;
    fprintf(stderr, "ISP DMA-BUF bytes=%lld\n", (long long)bytes);
    close(dma);
    puts("ready");
    fflush(stdout);
    // EOF, an explicit stop, or a watchdog stops the test.
    struct pollfd ctl = {.fd = STDIN_FILENO, .events = POLLIN};
    int result = poll(&ctl, 1, 25000);
    CALL(VIDIOC_STREAMOFF, type);
    req.count = 0;
    CALL(VIDIOC_REQBUFS, req);
    wrap.width = wrap.height = 0;
    CALL(SET_WRAP, wrap);
    close(fd);
    return result > 0 ? 0 : 7;
}
