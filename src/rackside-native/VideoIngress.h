// SPDX-License-Identifier: GPL-3.0-or-later
// macOS Moonlight overlay. Only the video thread owns this receive state.
// The session registers the optional timing sink before starting the thread.
#pragma once
#include <stdint.h>
typedef void (*RNIngressObserver)(unsigned frame, uint64_t readUS, unsigned queuedUS);
void RNSetIngressObserver(RNIngressObserver observer);
#ifdef RN_INGRESS_IMPL
#include <mach/mach_time.h>
#include <pthread/qos.h>
#include <sys/socket.h>
#include <time.h>
#include <errno.h>
#include <string.h>
static RNIngressObserver rnIngressObserver;
static mach_timebase_info_data_t rnIngressTimebase;
static int rnTimestamps;
void RNSetIngressObserver(RNIngressObserver observer) {
    rnIngressObserver = observer;
}
static void rnStartIngress(SOCKET s) {
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    int enabled=1;
    rnTimestamps=rnIngressObserver &&
        mach_timebase_info(&rnIngressTimebase)==KERN_SUCCESS &&
        setsockopt(s,SOL_SOCKET,SO_TIMESTAMP_MONOTONIC,&enabled,sizeof(enabled))==0;
}
typedef struct { uint64_t readUS; unsigned queuedUS; } RNIngress;
static int rnReadPacket(SOCKET s, char *buffer, int size, int useSelect, RNIngress *result) {
    // No extra syscalls, tracing or changed timeout semantics for daily use.
    if (!rnIngressObserver) return recvUdpSocket(s,buffer,size,useSelect,NULL,NULL);
    result->queuedUS=UINT32_MAX;
    int len;
    if (!rnTimestamps || useSelect) {
        len=recvUdpSocket(s,buffer,size,useSelect,NULL,NULL);
    } else {
        union { struct cmsghdr header; unsigned char bytes[CMSG_SPACE(sizeof(uint64_t))]; } control;
        struct iovec v={buffer,(size_t)size};
        struct msghdr msg={0};
        msg.msg_iov=&v;
        msg.msg_iovlen=1;
        msg.msg_control=control.bytes;
        do {
            msg.msg_controllen=sizeof(control);
            msg.msg_flags=0;
            len=(int)recvmsg(s,&msg,0);
        } while (len<0 && errno==ECONNREFUSED);
        if (len<0 && (errno==EINTR || errno==EWOULDBLOCK || errno==EAGAIN || errno==ETIMEDOUT)) return 0;
        if (len>0 && !(msg.msg_flags&MSG_CTRUNC)) {
            uint64_t now=mach_absolute_time();
            for(struct cmsghdr *c=CMSG_FIRSTHDR(&msg);c;c=CMSG_NXTHDR(&msg,c)) {
                if(c->cmsg_level!=SOL_SOCKET || c->cmsg_type!=SCM_TIMESTAMP_MONOTONIC ||
                   c->cmsg_len!=CMSG_LEN(sizeof(uint64_t))) continue;
                uint64_t arrival;
                memcpy(&arrival,CMSG_DATA(c),sizeof(arrival));
                if(!arrival || arrival>now) break;
                __uint128_t us=(__uint128_t)(now-arrival)*rnIngressTimebase.numer/rnIngressTimebase.denom/1000;
                if(us<UINT32_MAX) result->queuedUS=(unsigned)us;
                break;
            }
        }
    }
    if(len>0) result->readUS=clock_gettime_nsec_np(CLOCK_MONOTONIC)/1000;
    return len;
}
#endif
