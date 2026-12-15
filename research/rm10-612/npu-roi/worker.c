// SPDX-License-Identifier: GPL-2.0
// The optional worker is the only binary linked to Rockchip's RKNN runtime.
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "rknn_api.h"
#include "tiles.h"

static int64_t clock_ns(void) {
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)) exit(2);
    return (int64_t)ts.tv_sec*1000000000+ts.tv_nsec;
}

static int infer(rknn_context ctx,void *pix,struct text_map *map) {
#ifdef VE_ROI_RGA
    (void)pix;
#else
    rknn_input in={.index=0,.buf=pix,.size=PIX,.type=RKNN_TENSOR_UINT8,.fmt=RKNN_TENSOR_NHWC};
#endif
    rknn_output out={.index=0,.want_float=1};
    int64_t start=clock_ns();
#ifndef VE_ROI_RGA
    if(rknn_inputs_set(ctx,1,&in)) return -1;
#endif
    if(rknn_run(ctx,NULL) || rknn_outputs_get(ctx,1,&out,NULL))
        return -1;
    int valid=out.buf && out.size==NX*NY*sizeof(float);
    if(valid) text_select(out.buf,map);
    int rc=rknn_outputs_release(ctx,1,&out);
    map->infer_us=(uint32_t)((clock_ns()-start)/1000);
    return valid && !rc ? 0 : -1;
}

int main(int argc,char **argv) {
    if(argc!=2 || geteuid()==0) return 2;
    struct stat st;
#ifdef VE_ROI_RGA
    if(fstat(4,&st) || st.st_size!=((PIX+4095)&~4095)) return 3;
#else
    if(fstat(4,&st) || st.st_size!=PIX || !S_ISREG(st.st_mode)) return 3;
#endif
    void *image=mmap(NULL,PIX,PROT_READ,MAP_SHARED,4,0);
    if(image==MAP_FAILED) return 4;
#ifdef VE_ROI_RGA
    rknn_tensor_mem *dma=NULL;
#else
    close(4);
#endif
    rknn_context ctx=0;
    if(rknn_init(&ctx,argv[1],0,RKNN_FLAG_PRIOR_LOW,NULL)) return 5;
    rknn_input_output_num io={0};
    rknn_tensor_attr in={0},out={0};
    int code=6;
    if(rknn_query(ctx,RKNN_QUERY_IN_OUT_NUM,&io,sizeof(io)) || io.n_input!=1 || io.n_output!=1 ||
       rknn_query(ctx,RKNN_QUERY_INPUT_ATTR,&in,sizeof(in)) ||
       rknn_query(ctx,RKNN_QUERY_OUTPUT_ATTR,&out,sizeof(out)) ||
       in.n_elems!=PIX || out.n_elems!=NX*NY) goto cleanup;
#ifdef VE_ROI_RGA
    dma=rknn_create_mem_from_fd(ctx,4,image,(uint32_t)st.st_size,0);
    in.type=RKNN_TENSOR_UINT8;
    in.fmt=RKNN_TENSOR_NHWC;
    in.pass_through=0;
    if(!dma || in.size_with_stride>st.st_size || rknn_set_io_mem(ctx,dma,&in)) {
        fprintf(stderr,"RKNN input binding failed stride=%u\n",in.size_with_stride);
        goto cleanup;
    }
    fprintf(stderr,"RKNN input dma=1 stride=%u\n",in.size_with_stride);
#endif
    for(;;) {
        struct text_map map={0};
        ssize_t n=recv(3,&map.sof,sizeof(map.sof),MSG_TRUNC);
        if(n<0 && errno==EINTR) continue;
        if(!n) { code=0;break; }
        if(n!=sizeof(map.sof) || map.sof<=0 || infer(ctx,image,&map)) {code=7;break;}
        if(send(3,&map,sizeof(map),MSG_NOSIGNAL)!=sizeof(map)) {code=8;break;}
    }
cleanup:
#ifdef VE_ROI_RGA
    if(dma) rknn_destroy_mem(ctx,dma);
    close(4);
#endif
    rknn_destroy(ctx);
    munmap(image,PIX);
    return code;
}
