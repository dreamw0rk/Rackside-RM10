// Compiled into the pinned uStreamer. The worker owns one reference on the
// capture buffer for the entire call, including MPP output and any fallback.
#include <linux/videodev2.h>
#include <string.h>
#include <time.h>
#include "libs/memsink.h"
#include "pipeline.h"

typedef struct {
    Pipeline *pipe;
    uint8_t *packet;
    uint32_t serial;
    int request;
    double heartbeat;
} Capture;

static double stamp(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return ts.tv_sec+ts.tv_nsec*1e-9;
}

static void release_pipe(Capture *c) {
    hy_free(c->pipe);
    free(c->packet);
    *c=(Capture){0};
}

static void publish(Capture *c, us_memsink_s *sink, const us_frame_s *src) {
    us_frame_s dst={0};
    US_FRAME_COPY_META(src, &dst);
    dst.format=v4l2_fourcc('D','H','Y','2');
    dst.stride=0;
    dst.encode_begin_ts=stamp();
    int imported=0, key=0;
    if (!c->pipe && src->format==V4L2_PIX_FMT_NV12) {
        c->pipe=hy_create(src->width,src->height);
        c->packet=malloc(MAX_ACCESS+5);
    }
    int n=c->packet && c->pipe ? hy_frame(c->pipe,src->data,src->used,src->stride,
            src->dma_fd,(uint64_t)(dst.encode_begin_ts*1e6),c->request,c->packet+5,&key,&imported) : -1;
    dst.encode_end_ts=stamp();
    if (!n && dst.encode_end_ts<c->heartbeat) return;
    // The counter also covers HEVC. An idle pulse carries the last serial,
    // so even a lost final delta triggers repair without further movement.
    uint8_t error[6]={0,0,0,0,0,'!'};
    if (n<0) {
        dst.data=error; dst.used=sizeof(error); dst.key=true;
    } else {
        if (n) ++c->serial;
        memcpy(c->packet,&c->serial,4);
        c->packet[4]=imported;
        dst.data=c->packet; dst.used=5+n; dst.key=key;
    }
    c->heartbeat=dst.encode_end_ts+.050;
    us_memsink_wants_s wants={0};
    int rc=us_memsink_server_put(sink,&dst,&wants);
    if (n<0) release_pipe(c);
    else c->request=rc<0 || wants.key;
}
