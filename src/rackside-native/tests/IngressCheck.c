// SPDX-License-Identifier: GPL-3.0-or-later
// Loopback only. Check kernel arrival stamps and the normal fallback
// independently of network path, pairing or a video lease.
#include <assert.h>
#include <arpa/inet.h>
#include <stdio.h>
#include <unistd.h>
typedef int SOCKET;
static unsigned fallback;
static int recvUdpSocket(int fd,char *buf,int size,int useSelect,void *p,void *n) {
    (void)useSelect;(void)p;(void)n;
    fallback++;
    return (int)recv(fd,buf,size,0);
}
#define RN_INGRESS_IMPL
#include "../VideoIngress.h"
static void traced(unsigned n,uint64_t t,unsigned delay){
    (void)n; (void)t; (void)delay;
    assert(!"the socket reader must not call the observer");
}
int main(void){
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    struct sockaddr_in a={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    socklen_t alen=sizeof(a);
    assert(fd>=0 && !bind(fd,(struct sockaddr *)&a,alen));
    assert(!getsockname(fd,(struct sockaddr *)&a,&alen));
    struct timeval timeout={.tv_usec=90000};
    assert(!setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout)));
    char msg[12]={0};
    RNIngress r={0};
    rnStartIngress(fd);
    assert(sendto(fd,"one",3,0,(struct sockaddr *)&a,alen)==3);
    assert(rnReadPacket(fd,msg,sizeof(msg),0,&r)==3 && fallback==1);
    RNSetIngressObserver(traced);
    rnStartIngress(fd);
    assert(rnTimestamps);
    assert(sendto(fd,"two",3,0,(struct sockaddr *)&a,alen)==3);
    usleep(30000);
    assert(rnReadPacket(fd,msg,sizeof(msg),0,&r)==3 && fallback==1 && !memcmp(msg,"two",3));
    assert(r.queuedUS>=24000 && r.queuedUS<1000000 && r.readUS);
    printf("socket delay after 30ms hold: %u us\n",r.queuedUS);
    assert(rnReadPacket(fd,msg,sizeof(msg),0,&r)==0 && fallback==1);
    assert(sendto(fd,"end",3,0,(struct sockaddr *)&a,alen)==3);
    assert(rnReadPacket(fd,msg,sizeof(msg),1,&r)==3 && fallback==2 && r.queuedUS==UINT32_MAX);
    close(fd);
    puts("PASS receive timestamp, timeout, fallback, unobserved packets");
}
