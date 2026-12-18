// SPDX-License-Identifier: GPL-3.0-or-later
#import "ProfileRoute.h"
#include <arpa/inet.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/route.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>

RNPathKind RNInterfaceKind(NSString *name, BOOL gateway) {
    if (!name.length || [name hasPrefix:@"lo"]) return RNPathUnknown;
    for (NSString *prefix in @[@"utun",@"tun",@"tap",@"ppp",@"ipsec",@"wg",@"gif",@"gpd",@"zt"]) {
        if (![name hasPrefix:prefix] || name.length==prefix.length) continue;
        NSString *index=[name substringFromIndex:prefix.length];
        if ([index rangeOfCharacterFromSet:NSCharacterSet.decimalDigitCharacterSet.invertedSet].location==NSNotFound)
            return RNPathTunnel;
    }
    return gateway ? RNPathUnknown : RNPathLocal;
}

static int routeSocket(void) {
    int fd=socket(PF_ROUTE,SOCK_RAW,AF_INET);
    if (fd>=0 && (fcntl(fd,F_SETFD,FD_CLOEXEC)<0 || fcntl(fd,F_SETFL,O_NONBLOCK)<0)) {
        close(fd);
        return -1;
    }
    return fd;
}

// A read-only Darwin route lookup goes to the local kernel, not the host.
// Do not resolve names, inspect the SSID, probe KVM ports or send UDP.
RNPathKind RNPathForHost(NSString *host, NSString **interface) {
    if (interface) *interface=nil;
    struct { struct rt_msghdr h; struct sockaddr_in dest; struct sockaddr_dl link; } request={0};
    if (!host.length || inet_pton(AF_INET,host.UTF8String,&request.dest.sin_addr)!=1) return RNPathUnknown;
    int fd=routeSocket();
    if (fd<0) return RNPathUnknown;
    request.h.rtm_msglen=sizeof(request);
    request.h.rtm_version=RTM_VERSION;
    request.h.rtm_type=RTM_GET;
    request.h.rtm_addrs=RTA_DST|RTA_IFP;
    request.h.rtm_seq=(int)arc4random();
    request.dest.sin_family=AF_INET;
    request.dest.sin_len=sizeof(request.dest);
    request.link.sdl_family=AF_LINK;
    request.link.sdl_len=sizeof(request.link);
    RNPathKind result=RNPathUnknown;
    if (write(fd,&request,sizeof(request))==sizeof(request)) {
        // RTM_GET queues its reply synchronously. Bound unrelated events and
        // never wait on the UI thread during a network transition.
        for (int i=0;i<32;i++) {
            union { struct rt_msghdr h; char bytes[2048]; } reply;
            ssize_t n=recv(fd,&reply,sizeof(reply),0);
            if (n<=0) break;
            const struct rt_msghdr *r=&reply.h;
            if (n<(ssize_t)sizeof(*r) || r->rtm_version!=RTM_VERSION || r->rtm_type!=RTM_GET ||
                r->rtm_pid!=getpid() || r->rtm_seq!=request.h.rtm_seq) continue;
            if (r->rtm_errno || !(r->rtm_flags&RTF_UP) || (r->rtm_flags&(RTF_REJECT|RTF_BLACKHOLE))) break;
            char name[IF_NAMESIZE];
            if (if_indextoname(r->rtm_index,name)) {
                NSString *device=@(name);
                if (interface) *interface=device;
                result=RNInterfaceKind(device,(r->rtm_flags&RTF_GATEWAY)!=0);
            }
            break;
        }
    }
    close(fd);
    return result;
}

// Listen only while idle in automatic mode. Ignore route lookups (including
// our own), neighbour cache churn and non-routing messages.
dispatch_source_t RNWatchPaths(dispatch_block_t changed) {
    int fd=routeSocket();
    if (fd<0) return nil;
    dispatch_source_t source=dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,fd,0,dispatch_get_main_queue());
    if (!source) { close(fd); return nil; }
    dispatch_source_set_cancel_handler(source,^{ close(fd); });
    dispatch_source_set_event_handler(source,^{
        BOOL dirty=NO;
        for (int i=0;i<64;i++) {
            union { struct rt_msghdr h; char bytes[2048]; } msg;
            ssize_t n=recv(fd,&msg,sizeof(msg),0);
            if (n<4) break;
            switch (msg.h.rtm_type) {
                case RTM_ADD: case RTM_DELETE: case RTM_CHANGE: case RTM_REDIRECT:
                    if (n>=(ssize_t)sizeof(msg.h) && !(msg.h.rtm_flags&(RTF_LLINFO|RTF_WASCLONED))) dirty=YES;
                    break;
                case RTM_IFINFO: case RTM_NEWADDR: case RTM_DELADDR:
                    dirty=YES;
                    break;
            }
        }
        if (dirty) changed();
    });
    dispatch_resume(source);
    return source;
}
