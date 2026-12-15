// SPDX-License-Identifier: GPL-2.0
// Linear RGB3, RC2.4. No pixel pointer or NV12 fallback in this submission path.
#pragma once
#include <linux/dma-buf.h>
typedef struct { int fd; MppBuffer mpp; } RgbSlot4;
static unsigned rgb_stride4, rgb_imports4, rgb_completions4;
static MppFrameFormat rgb_fmt4=MPP_FMT_RGB888;
static int direct4;

static void rgb_config4(unsigned stride){
    Encoder *v=main_enc;
    CHECK4(v && stride>=3*FW4 && !(stride%64) && !v->index);
    rgb_stride4=stride;
    struct { const char *k; RK_S32 x; } fields[]={
        {"prep:width",FW4},{"prep:height",FH4},
        {"prep:hor_stride",stride},{"prep:ver_stride",FH4},
        {"prep:format",rgb_fmt4},{"prep:colorspace",MPP_FRAME_SPC_BT709},
        {"prep:colorprim",MPP_FRAME_PRI_BT709},{"prep:colortrc",MPP_FRAME_TRC_BT709},
        {"prep:colorrange",MPP_FRAME_RANGE_MPEG}
    };
    CHECK4(!v->api->control(v->ctx,MPP_ENC_GET_CFG,v->cfg));
    for(unsigned i=0;i<sizeof(fields)/sizeof(*fields);i++)
        CHECK4(!mpp_enc_cfg_set_s32(v->cfg,fields[i].k,fields[i].x));
    CHECK4(!v->api->control(v->ctx,MPP_ENC_SET_CFG,v->cfg));
    CHECK4(!v->api->control(v->ctx,MPP_ENC_GET_CFG,v->cfg));
    for(unsigned i=0;i<sizeof(fields)/sizeof(*fields);i++){
        RK_S32 val=-1;
        CHECK4(!mpp_enc_cfg_get_s32(v->cfg,fields[i].k,&val));
        if(val!=fields[i].x)fprintf(stderr,"%s got=%d expected=%d\n",fields[i].k,val,fields[i].x);
        CHECK4(val==fields[i].x);
    }
    // Release the common adapter's unused scratch allocation before REQBUFS.
    CHECK4(!mpp_buffer_put(v->buffer));
    v->buffer=NULL;
    fprintf(stderr,"rgb-config pitch=%u swap=%d csc=709 range=limited\n",stride,rgb_fmt4==MPP_FMT_BGR888);
}

static RgbSlot4 rgb_import4(int fd,size_t capacity){
    struct stat original,imported;
    size_t active=(size_t)rgb_stride4*FH4;
    CHECK4(fd>=0 && active && capacity>=active && !fstat(fd,&original));
    CHECK4(original.st_size>0 && (uint64_t)original.st_size>=active);
    MppBufferInfo info={.type=MPP_BUFFER_TYPE_EXT_DMA,.fd=fd,.size=active};
    RgbSlot4 slot={.fd=fd};
    CHECK4(!mpp_buffer_import(&slot.mpp,&info) && slot.mpp);
    int accepted=mpp_buffer_get_fd(slot.mpp);
    CHECK4(accepted>=0 && !fstat(accepted,&imported) &&
           original.st_dev==imported.st_dev && original.st_ino==imported.st_ino &&
           mpp_buffer_get_size(slot.mpp)>=active);
    rgb_imports4++;
    return slot;
}
static RgbSlot4 rgb_export4(int fd,unsigned index,size_t capacity){
    struct v4l2_exportbuffer e={.index=index,.plane=0,.type=V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE,
                                .flags=O_CLOEXEC|O_RDWR,.fd=-1};
    CHECK4(!ioctl(fd,VIDIOC_EXPBUF,&e));
    return rgb_import4(e.fd,capacity);
}
static void rgb_sync4(RgbSlot4 *slot,int end){
    struct dma_buf_sync s={.flags=DMA_BUF_SYNC_READ | (end?DMA_BUF_SYNC_END:DMA_BUF_SYNC_START)};
    int rc;
    do rc=ioctl(slot->fd,DMA_BUF_IOCTL_SYNC,&s);while(rc<0 && (errno==EINTR || errno==EAGAIN));
    CHECK4(!rc);
}
static void rgb_release4(RgbSlot4 *slot){
    CHECK4(!mpp_buffer_put(slot->mpp));
    CHECK4(!close(slot->fd));
    slot->fd=-1;slot->mpp=NULL;
}
// Exactly one complete HEVC AU per submit. Hold the input until the output
// bearing this PTS has arrived. Exit instead of recycling on any error.
static int rgb_encode4(MppBuffer input,int idr){
    Encoder *v=main_enc;
    MppFrame f=NULL;
    MppPacket packet=NULL;
    CHECK4(input && !v->buffer && !v->parts);
    if(idr || !v->index)CHECK4(!v->api->control(v->ctx,MPP_ENC_SET_IDR_FRAME,NULL));
    CHECK4(!mpp_frame_init(&f));
    mpp_frame_set_width(f,FW4);mpp_frame_set_height(f,FH4);
    mpp_frame_set_hor_stride(f,rgb_stride4);mpp_frame_set_ver_stride(f,FH4);
    mpp_frame_set_fmt(f,rgb_fmt4);
    mpp_frame_set_colorspace(f,MPP_FRAME_SPC_BT709);
    mpp_frame_set_color_range(f,MPP_FRAME_RANGE_MPEG);
    mpp_frame_set_color_primaries(f,MPP_FRAME_PRI_BT709);
    mpp_frame_set_color_trc(f,MPP_FRAME_TRC_BT709);
    mpp_frame_set_pts(f,v->index);
    mpp_frame_set_buffer(f,input);
    CHECK4(mpp_frame_get_buffer(f)==input && !v->api->encode_put_frame(v->ctx,f));
    CHECK4(!v->api->encode_get_packet(v->ctx,&packet) && packet);
    CHECK4(mpp_packet_get_pts(packet)==v->index && !mpp_packet_is_partition(packet));
    size_t size=mpp_packet_get_length(packet);
    CHECK4(size>=6 && size<=2*FP4 && mpp_packet_get_pos(packet));
    // Compressed bytes only. This packet is extended by the optional SEI.
    memcpy(au,mpp_packet_get_pos(packet),size);
    CHECK4(!mpp_packet_deinit(&packet) && !mpp_frame_deinit(&f));
    v->index++;
    rgb_completions4++;
    return (int)size;
}

// No HDMI access in this command. Test the channel order on a generated DRM
// buffer before the capture trial. Stdout is only the synthetic access unit.
static void rgb_fixture4(void){
    CHECK4(!isatty(STDOUT_FILENO));
    rgb_config4(3*FW4);
    MppBuffer seed=NULL;
    size_t capacity=(size_t)rgb_stride4*((FH4+63)&~63);
    CHECK4(!mpp_buffer_get(main_enc->group,&seed,capacity) && seed);
    CHECK4(!mpp_buffer_sync_begin(seed));
    uint8_t *p=mpp_buffer_get_ptr(seed);
    CHECK4(p);
    const uint8_t bars[][3]={{0,0,0},{255,255,255},{255,0,0},{0,255,0},{0,0,255},{128,128,128}};
    for(int y=0;y<FH4;y++)for(int x=0;x<FW4;x++)
        memcpy(p+(y*FW4+x)*3,bars[x/(FW4/6)],3);
    CHECK4(!mpp_buffer_sync_end(seed));
    RgbSlot4 slot=rgb_import4(dup(mpp_buffer_get_fd(seed)),capacity);
    int size=rgb_encode4(slot.mpp,1);
    CHECK4(fwrite(au,1,size,stdout)==(size_t)size && !fflush(stdout));
    rgb_release4(&slot);
    CHECK4(!mpp_buffer_put(seed));
}
