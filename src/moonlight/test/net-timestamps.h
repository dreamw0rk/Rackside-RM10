// macOS lab-only hooks for the single encrypted video receive thread.
// Bound the trace. No frame data or network identifiers are retained.
#include <mach/mach_time.h>
#include <inttypes.h>
#include <time.h>

struct rx_measurement {
    uint32_t frame;
    uint64_t kernel, user;
};
static struct rx_measurement net_log[131072];
static size_t net_size;
static mach_timebase_info_data_t scale;
static uint64_t rx_kernel, rx_user;
static int net_failed;

static void net_init(SOCKET sock) {
    int one=1;
    net_size=0;
    net_failed = mach_timebase_info(&scale)!=KERN_SUCCESS ||
        setsockopt(sock,SOL_SOCKET,SO_TIMESTAMP_MONOTONIC,&one,sizeof(one)) != 0;
}

static int net_receive(SOCKET sock,char *buf,int size,bool use_select) {
    for (;;) {
        if(use_select){
            struct pollfd fd={.fd=sock,.events=POLLIN};
            int ready=pollSockets(&fd,1,UDP_RECV_POLL_TIMEOUT_MS);
            if(ready<=0) return ready;
        }
        union {struct cmsghdr align; unsigned char data[128];} aux;
        struct iovec iov={buf,(size_t)size};
        struct msghdr msg={.msg_iov=&iov,.msg_iovlen=1,.msg_control=aux.data,
                          .msg_controllen=sizeof(aux.data)};
        int n=(int)recvmsg(sock,&msg,0);
        if(n<0) {
            if(errno==EINTR || errno==ECONNREFUSED) continue;
            if(errno==EWOULDBLOCK || errno==ETIMEDOUT) return 0;
            return -1;
        }
        rx_user=clock_gettime_nsec_np(CLOCK_MONOTONIC);
        uint64_t up=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
        rx_kernel=0;
        for(struct cmsghdr *a=CMSG_FIRSTHDR(&msg);a;a=CMSG_NXTHDR(&msg,a)){
            if(a->cmsg_level!=SOL_SOCKET || a->cmsg_type!=SCM_TIMESTAMP_MONOTONIC ||
               a->cmsg_len<CMSG_LEN(sizeof(uint64_t))) continue;
            uint64_t ticks;
            memcpy(&ticks,CMSG_DATA(a),sizeof(ticks));
            if(!scale.denom) break;
            uint64_t stamp=(uint64_t)((__uint128_t)ticks*scale.numer/scale.denom);
            if(stamp<=up && up-stamp<2000000000ULL) rx_kernel=rx_user-(up-stamp);
        }
        if(!rx_kernel || (msg.msg_flags&(MSG_TRUNC|MSG_CTRUNC))) net_failed=1;
        return n;
    }
}

static void net_record(PRTP_PACKET packet,int bytes) {
    size_t offset=sizeof(*packet)+((packet->header&FLAG_EXTENSION)?4:0);
    if (bytes<0 || (size_t)bytes<offset+sizeof(NV_VIDEO_PACKET)) return;
    if (net_size>=sizeof(net_log)/sizeof(net_log[0])) {net_failed=1; return;}
    uint32_t frame;
    memcpy(&frame,(char *)packet+offset+offsetof(NV_VIDEO_PACKET,frameIndex),sizeof(frame));
    net_log[net_size++]=(struct rx_measurement){LE32(frame),rx_kernel/1000,rx_user/1000};
}

static void net_finish(void) {
    const char *path=getenv("RM10_VIDEO_TIMES");
    if(!path) return;
    FILE *f=fopen(path,"wx");
    if(!f) {Limelog("Cannot open new video timing file\n");return;}
    for(size_t i=0;i<net_size;++i)
        fprintf(f,"%" PRIu32 " %" PRIu64 " %" PRIu64 "\n",net_log[i].frame,net_log[i].kernel,net_log[i].user);
    fputs(net_failed?"invalid\n":"done\n",f);
    fclose(f);
}
