// SPDX-License-Identifier: GPL-2.0
// Optional receiver for HEVC suffix SEI transported by Moonlight.
// A missing record always displays the ordinary primary frame.
#pragma once
#include "extension.h"
#include "vt422.h"

static uint8_t side_au[DETAIL_LIMIT];
static uint32_t cached_id,requested_id;
static size_t side_size;
static FILE *detail_log;
static CVPixelBufferRef current_frame,previous_frame;
static int previous_number;
static void detail_reset(void) {
    if(current_frame) CVPixelBufferRelease(current_frame);
    current_frame=NULL;
    if(previous_frame) CVPixelBufferRelease(previous_frame);
    previous_frame=NULL;
    previous_number=-2;
    if(detail_log) fclose(detail_log);
    detail_log=NULL;
    cached_id=requested_id=0;
    side_size=0;
    release_decoders();
    memset(side_au,0,sizeof(side_au));
    memset(uv422,0,sizeof(uv422));
}
static void detail_open(const char *name) {
    char path[1024];
    int n=snprintf(path,sizeof(path),"%s.detail",name);
    if(n>0 && n<(int)sizeof(path)) detail_log=fopen(path,"w");
}
// Keep the complete reconstructed buffer available to a presentation sink.
// The timing build must perform the same stores even when no window is open.
typedef void (*presentation_sink)(CVPixelBufferRef, const uint8_t *);
static presentation_sink display_sink;
void set_display_sink(presentation_sink cb) { display_sink=cb; }
static int detail_finish(int frame,uint64_t *done) {
    int rc=0;
    uint64_t start=decoder_us();
    if(requested_id && side_size) {
        cached_id=0;
        rc=decode(&detail,side_au,(int)side_size);
        if(!rc) cached_id=requested_id;
    }
    uint64_t decoded=decoder_us();
    if(requested_id && !rc) {
        if(cached_id!=requested_id) rc=43;
        else if((requested_id&0x80000000u) && !base_equal(frame,previous_number,previous_frame,current_frame)) rc=44;
        else rc=compose422(current_frame,detail.pic);
    }
    if(requested_id && !rc) __asm__ volatile("" :: "r"(uv422) : "memory");
    if(previous_frame) CVPixelBufferRelease(previous_frame);
    previous_frame=current_frame ? CVPixelBufferRetain(current_frame) : NULL;
    previous_number=frame;
    uint64_t ready=decoder_us();
    if(requested_id) *done=ready;
    if(detail_log) fprintf(detail_log,"%d %u %zu %d %llu %llu\n",frame,requested_id,
                         side_size,rc,(unsigned long long)(decoded-start),
                         (unsigned long long)(ready-decoded));
    return requested_id && !rc;
}
