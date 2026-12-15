// Optional early copy of a HEVC prefix to the local user-session socket.
// The complete DHY2 packet stays intact for Hybrid and keyframe recovery.
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/utsname.h>

#define ML_STATE "/run/rm10-moonlight/state/"
#define PREFIX_PATH ML_STATE "hevc.sock"

enum split_mode { FRAME_WHOLE, FRAME_JOIN, FRAME_EARLY };

static int lab_marker(const char *name) {
    struct stat info;
    return !lstat(name, &info) && S_ISREG(info.st_mode);
}

static enum split_mode split_mode_for_lease(int w, int h, int direct) {
    struct utsname kernel;
    struct stat peer;
    if (w != 2304 || h != 1440 || uname(&kernel) ||
        strcmp(kernel.release, "6.12.69-rm10-slice1")) return FRAME_WHOLE;

    if (direct)
        return lab_marker(ML_STATE "live-native-slices") ? FRAME_EARLY : FRAME_WHOLE;
    // A killed source may leave an owned socket on disk. Only split
    // when the new session explicitly requests it.
    if (lab_marker(ML_STATE "live-slices")) {
        if (!lstat(PREFIX_PATH, &peer) && S_ISSOCK(peer.st_mode) &&
            peer.st_uid == geteuid()) return FRAME_EARLY;
        return FRAME_WHOLE;
    }
#ifdef VE_LAB_TIMING
    if (lab_marker(ML_STATE "live-join") && lab_marker(ML_STATE "live-timing"))
        return FRAME_JOIN;
#endif
    return FRAME_WHOLE;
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
