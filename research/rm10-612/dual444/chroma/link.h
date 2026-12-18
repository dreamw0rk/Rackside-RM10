// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <linux/dma-heap.h>
#include <linux/dma-buf.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#define C14DIR "/run/rm10-chroma14"
enum { WIDTH14=2304, HEIGHT14=1440, INPUT14=WIDTH14*HEIGHT14*3, OUT14=INPUT14/2 };
typedef struct {
    unsigned seq,rows,layout,rga,run,export_us;
    int zp;
    float scale;
} Result14;
static inline int pass14(int sock, int transmit,int fd,void *p,size_t len){
    struct iovec v={p,len};
    union {struct cmsghdr align;char bytes[CMSG_SPACE(sizeof(int))];} control={0};
    struct msghdr msg={.msg_iov=&v,.msg_iovlen=1,.msg_control=control.bytes,.msg_controllen=sizeof(control.bytes)};
    struct cmsghdr *h=CMSG_FIRSTHDR(&msg);
    if(transmit){
        h->cmsg_level=SOL_SOCKET;h->cmsg_type=SCM_RIGHTS;h->cmsg_len=CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(h),&fd,sizeof(fd));
        return sendmsg(sock,&msg,MSG_NOSIGNAL)==(ssize_t)len?0:-1;
    }
    ssize_t got=recvmsg(sock,&msg,MSG_CMSG_CLOEXEC);
    if(got<=0)return -1;
    int result=-1;
    for(h=CMSG_FIRSTHDR(&msg);h;h=CMSG_NXTHDR(&msg,h)){
        if(h->cmsg_level!=SOL_SOCKET || h->cmsg_type!=SCM_RIGHTS)continue;
        for(size_t j=0;j+sizeof(int)<=h->cmsg_len-CMSG_LEN(0);j+=sizeof(int)){
            int val;memcpy(&val,CMSG_DATA(h)+j,sizeof(int));
            if(result<0)result=val;else close(val);
        }
    }
    if(got!=(ssize_t)len || (msg.msg_flags&(MSG_CTRUNC|MSG_TRUNC))){
        if(result>=0)close(result);
        return -1;
    }
    return result;
}
static inline int alloc14(const char *heap){
    int h=open(heap,O_RDWR|O_CLOEXEC);
    if(h<0)return -1;
    struct dma_heap_allocation_data rq={.len=INPUT14,.fd_flags=O_CLOEXEC|O_RDWR};
    int rc=ioctl(h,DMA_HEAP_IOCTL_ALLOC,&rq);close(h);
    return rc?-1:(int)rq.fd;
}
static inline uint64_t us14(void){
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return 1000000ull*t.tv_sec+t.tv_nsec/1000;
}
