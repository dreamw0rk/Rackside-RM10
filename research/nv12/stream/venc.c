// Single-frame-in/single-access-unit-out adapter for Rackside's Rockchip MPP.
// Match the Direct AVC rate control and Baseline profile. Use HEVC Main for H.265.
#include <rk_mpi.h>
#include <rk_venc_cfg.h>
#include <mpp_buffer.h>
#include <mpp_frame.h>
#include <mpp_packet.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    MppCtx ctx;
    MppApi *api;
    MppEncCfg cfg;
    MppBufferGroup group;
    MppBuffer buffer;
    int w, h, ready;
    int64_t index;
} Encoder;

void ve_free(Encoder *v) {
    if (!v) return;
    if (v->ready) v->api->reset(v->ctx);
    if (v->ctx) mpp_destroy(v->ctx);
    if (v->cfg) mpp_enc_cfg_deinit(v->cfg);
    if (v->buffer) mpp_buffer_put(v->buffer);
    if (v->group) mpp_buffer_group_put(v->group);
    free(v);
}

#define TRY(call) do { int err = (call); if (err) { \
    fprintf(stderr,"MPP failed: %s (%d)\n",#call,err); goto fail; } } while(0)
#define SET(key, value) TRY(mpp_enc_cfg_set_s32(v->cfg,key,value))

// Only the Moonlight capture variant opts into higher HEVC rates.
#ifndef VE_HEVC_MAX_KBPS
#define VE_HEVC_MAX_KBPS 20000
#endif

Encoder *ve_create(int w, int h, int codec, int kbps, int gop) {
    if (w < 128 || w > 3840 || h < 128 || h > 2160 || w%16 || h%2 ||
        (codec!=264 && codec!=265) || kbps<25 ||
        kbps>(codec==265 ? VE_HEVC_MAX_KBPS : 20000) || gop<0 || gop>600) return NULL;
    Encoder *v = calloc(1,sizeof(*v));
    if (!v) return NULL;
    v->w=w; v->h=h;
    MppCodingType type = codec==264 ? MPP_VIDEO_CodingAVC : MPP_VIDEO_CodingHEVC;
    int rate = kbps*1000, fps = (w<=2560 && h<=1440 && codec==265) || h<=1080 ? 60 : 30;
    MppPollType timeout = (MppPollType)2000;
    MppEncHeaderMode header = MPP_ENC_HEADER_MODE_EACH_IDR;
    TRY(mpp_check_support_format(MPP_CTX_ENC,type));
    TRY(mpp_create(&v->ctx,&v->api));
    TRY(v->api->control(v->ctx,MPP_SET_OUTPUT_TIMEOUT,&timeout));
    TRY(mpp_init(v->ctx,MPP_CTX_ENC,type));
    v->ready=1;
    TRY(mpp_enc_cfg_init(&v->cfg));
    TRY(v->api->control(v->ctx,MPP_ENC_GET_CFG,v->cfg));
    SET("prep:width", w); SET("prep:height", h);
    SET("prep:hor_stride", w); SET("prep:ver_stride", h);
    SET("prep:format", MPP_FMT_YUV420SP);
    SET("rc:mode", MPP_ENC_RC_MODE_VBR);
    SET("rc:bps_target", rate); SET("rc:bps_max", rate/16*17); SET("rc:bps_min", rate/16);
    SET("rc:fps_in_flex", 0); SET("rc:fps_in_num", fps); SET("rc:fps_in_denom", 1);
    SET("rc:fps_out_flex", 0); SET("rc:fps_out_num", fps); SET("rc:fps_out_denom", 1);
    SET("rc:gop", gop);
    SET("codec:type", type);
    if (codec==264) {
        SET("h264:profile", 66); SET("h264:level", h>1080?51:41);
        SET("h264:cabac_en", 0); SET("h264:trans8x8", 0);
    }
    TRY(v->api->control(v->ctx,MPP_ENC_SET_CFG,v->cfg));
    TRY(v->api->control(v->ctx,MPP_ENC_SET_HEADER_MODE,&header));
    TRY(mpp_buffer_group_get_internal(&v->group,MPP_BUFFER_TYPE_DRM));
    size_t alloc = (size_t)((w+63)&~63)*((h+63)&~63)*3/2;
    TRY(mpp_buffer_get(v->group,&v->buffer,alloc));
    return v;
fail:
    ve_free(v);
    return NULL;
}

// The capture worker holds its V4L2 reference until encode_get_packet returns.
// A rejected import or padded input uses the original packed copy path.
int ve_frame_dma(Encoder *v, const void *src, size_t len, void *out, size_t cap, int key,
                 int fd, int *imported) {
    MppFrame f = NULL;
    MppPacket p = NULL;
    MppBuffer dma = NULL;
    if (!v || len != (size_t)v->w*v->h*3/2) return -1;
    *imported = 0;
    if (fd >= 0) {
        MppBufferInfo info = {0};
        info.type = MPP_BUFFER_TYPE_EXT_DMA;
        info.fd = fd;
        info.size = len;
        if (mpp_buffer_import(&dma, &info) != MPP_OK) dma = NULL;
    }
    if (dma) {
        *imported = 1;
    } else {
        void *mapped = mpp_buffer_get_ptr(v->buffer);
        if (!mapped) return -1;
        TRY(mpp_buffer_sync_begin(v->buffer));
        memcpy(mapped,src,len);
        TRY(mpp_buffer_sync_end(v->buffer));
    }
    if (key || !v->index) TRY(v->api->control(v->ctx,MPP_ENC_SET_IDR_FRAME,NULL));
    TRY(mpp_frame_init(&f));
    mpp_frame_set_width(f,v->w);
    mpp_frame_set_height(f,v->h);
    mpp_frame_set_hor_stride(f,v->w);
    mpp_frame_set_ver_stride(f,v->h);
    mpp_frame_set_fmt(f,MPP_FMT_YUV420SP);
    mpp_frame_set_pts(f,v->index);
    mpp_frame_set_buffer(f,dma ? dma : v->buffer);
    TRY(v->api->encode_put_frame(v->ctx,f));
    mpp_frame_deinit(&f);
    TRY(v->api->encode_get_packet(v->ctx,&p));
    if (!p || mpp_packet_get_pts(p) != v->index || mpp_packet_is_partition(p)) goto fail;
    size_t n = mpp_packet_get_length(p);
    if (!n || n>cap) goto fail;
    memcpy(out,mpp_packet_get_pos(p),n);
    mpp_packet_deinit(&p);
    if (dma) mpp_buffer_put(dma);
    v->index++;
    return (int)n;
fail:
    if (p) mpp_packet_deinit(&p);
    if (dma) mpp_buffer_put(dma);
    if (f) mpp_frame_deinit(&f);
    return -1;
}

int ve_frame(Encoder *v, const void *src, size_t len, void *out, size_t cap, int key) {
    int imported;
    return ve_frame_dma(v,src,len,out,cap,key,-1,&imported);
}
