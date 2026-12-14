// Optional early copy of a HEVC prefix to the local user-session socket.
// The complete DHY2 packet stays intact for Hybrid and keyframe recovery.
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/utsname.h>

#define PREFIX_PATH "/run/rm10-moonlight/state/hevc.sock"
static int can_split(int w, int h) {
    struct utsname kernel;
    struct stat peer;
    return w == 2304 && h == 1440 && !uname(&kernel) &&
        !strcmp(kernel.release, "6.12.69-rm10-slice1") &&
        !lstat(PREFIX_PATH, &peer) && S_ISSOCK(peer.st_mode) && peer.st_uid == geteuid();
}

static void post_prefix(void *stamp, const void *data, size_t n) {
    // Drop rather than delay capture when the optional reader is absent.
    // Even a small AU emits a wakeup, so the reader goes back to the sink.
    struct sockaddr_un addr = {.sun_family=AF_UNIX, .sun_path=PREFIX_PATH};
    struct iovec iov[2] = {{stamp, sizeof(uint64_t)}, {(void *)data, n}};
    struct msghdr msg = {.msg_name=&addr, .msg_namelen=sizeof(addr),
        .msg_iov=iov, .msg_iovlen=(n >= 4096 && n <= 163840) ? 2 : 1};
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return;
    if (sendmsg(fd,&msg,MSG_DONTWAIT|MSG_NOSIGNAL) < 0 && errno == EMSGSIZE) {
        msg.msg_iovlen=1;
        (void)sendmsg(fd,&msg,MSG_DONTWAIT|MSG_NOSIGNAL);
    }
    close(fd);
}
