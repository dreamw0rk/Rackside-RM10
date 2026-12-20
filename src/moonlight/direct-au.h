// SPDX-License-Identifier: GPL-2.0
// Moonlight HEVC handoff. The only writer is the MPP capture thread.
#pragma once
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef ML_STATE
#define ML_STATE "/run/rm10-moonlight/state/"
#endif
#define ML_LEASE ML_STATE "hdmi.lease"
#define ML_LEASE_MAGIC 0x524d3130u

static inline int au_recent(struct stat *st) {
    int fd = open(ML_LEASE, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return 0;
    if (fstat(fd, st) || !S_ISREG(st->st_mode) || st->st_uid != geteuid() ||
        (st->st_size != 4 && st->st_size != 16)) {
        close(fd);
        return 0;
    }
    if (st->st_size == 16) {
        uint8_t buf[16];
        uint32_t magic = 0;
        uint64_t stamp = 0;
        struct timespec mono;
        int ok = read(fd, buf, 16) == 16 && !clock_gettime(CLOCK_MONOTONIC, &mono);
        close(fd);
        if (!ok)
            return 0;
        memcpy(&magic, buf + 4, 4);
        memcpy(&stamp, buf + 8, 8);
        uint64_t now = (uint64_t)mono.tv_sec * 1000000000ULL + (uint64_t)mono.tv_nsec;
        return magic == ML_LEASE_MAGIC && now >= stamp && (now - stamp) < 750000000ULL;
    }
    close(fd);
    struct timespec rt;
    if (clock_gettime(CLOCK_REALTIME, &rt))
        return 0;
    int64_t age =
        (rt.tv_sec - st->st_mtim.tv_sec) * 1000000000LL + rt.tv_nsec - st->st_mtim.tv_nsec;
    return age >= 0 && age < 750000000;
}

static inline int au_address(ino_t ino, struct sockaddr_un *addr) {
    struct stat st;
    int n = snprintf(addr->sun_path, sizeof(addr->sun_path), ML_STATE "au-%llu.sock",
                     (unsigned long long)ino);
    return n > 0 && (size_t)n < sizeof(addr->sun_path) && !lstat(addr->sun_path, &st) &&
           S_ISSOCK(st.st_mode) && st.st_uid == geteuid() && !(st.st_mode & 077);
}

static inline int au_demand(void) {
    struct stat st;
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    return au_recent(&st) && au_address(st.st_ino, &addr);
}

typedef struct {
    int fd, enabled, mirror, partial;
    uint64_t stamp, ready;
    uint8_t flags;
} AuLink;

static inline void au_close(AuLink *link) {
    if (link->fd >= 0)
        close(link->fd);
    link->fd = -1;
}

static inline unsigned au_mode(unsigned w,unsigned h) {
    return w == 3440 ? 4 : w == 2560 ? 1 : w == 2304 ? 2 : h == 1200 ? 3 : 0;
}

static inline void au_begin(AuLink *link, ino_t ino, int *key, uint64_t stamp, int w, int h) {
    link->stamp = stamp;
    link->ready = 0;
    link->partial = 0;
    if (!link->enabled)
        return;
    if (link->fd >= 0) {
        char idr[64];
        ssize_t got = recv(link->fd, idr, sizeof(idr), MSG_DONTWAIT);
        if (got > 0)
            *key = 1;
        else if (!got || (errno != EAGAIN && errno != EINTR))
            au_close(link);
    }
    if (link->fd < 0) {
        struct sockaddr_un addr = {.sun_family = AF_UNIX};
        if (!au_address(ino, &addr))
            return;
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd < 0)
            return;
        struct ucred peer;
        socklen_t n = sizeof(peer);
        if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) ||
            getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &n) || n != sizeof(peer) ||
            peer.uid != geteuid()) {
            close(fd);
            return;
        }
        link->fd = fd;
        *key = 1;
    }
    unsigned mode = au_mode(w,h);
    link->flags = (uint8_t)((mode << 1) | !!*key);
}

static inline uint64_t au_clock(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

// The borrowed packet remains valid through sendmsg. On a partial write,
// either finish that AU within the deadline or close this byte stream. A new
// connection always starts with IDR. Never block capture behind a slow reader.
static inline int au_send(AuLink *link, const void *data, size_t count, uint64_t ready) {
    uint8_t header[13];
    uint32_t size = (uint32_t)count;
    if (count < 5 || count > (8U << 20))
        return -1;
    memcpy(header, &size, 4);
    memcpy(header + 4, &link->stamp, 8);
    header[12] = link->flags;
    struct iovec v[] = {{header, sizeof(header)}, {(void *)data, count}};
    struct msghdr msg = {.msg_iov = v, .msg_iovlen = 2};
    uint64_t until = ready + 8000;
    while (msg.msg_iovlen) {
        ssize_t bytes = sendmsg(link->fd, &msg, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (bytes > 0) {
            while (msg.msg_iovlen && (size_t)bytes >= msg.msg_iov->iov_len) {
                bytes -= (ssize_t)msg.msg_iov->iov_len;
                msg.msg_iov++;
                msg.msg_iovlen--;
            }
            if (bytes) {
                msg.msg_iov->iov_base = (uint8_t *)msg.msg_iov->iov_base + bytes;
                msg.msg_iov->iov_len -= bytes;
            }
            if (!msg.msg_iovlen)
                return 0;
        } else if (bytes < 0 && errno == EAGAIN) {
            struct pollfd p = {.fd = link->fd, .events = POLLOUT};
            if (poll(&p, 1, 1) < 0 && errno != EINTR)
                return -1;
        } else if (!bytes || errno != EINTR)
            return -1;
        if (au_clock() >= until)
            return -1;
    }
    return 0;
}

static inline int au_packet(void *opaque, const void *data, size_t count) {
    AuLink *link = opaque;
    link->ready = au_clock();
    if (link->enabled && link->fd >= 0 && au_send(link, data, count, link->ready))
        au_close(link);
    return link->enabled && !link->mirror;
}

// Native split HEVC only. IDRs and small or one-piece frames use the
// complete legacy output for a single send after EOI. Never resubmit the
// first bytes after committing a prefix, even on a writer timeout.
static inline int au_split(void *opaque, const void *data, size_t count, int first, int last) {
    AuLink *link = opaque;
    uint64_t ready = au_clock();
    if (first) {
        if (last || (link->flags & 1) || count < 4096 || count > 163840)
            return 0;
        link->partial = 1;
        link->ready = ready;
        link->flags |= 0x80;
    } else {
        if (!link->partial)
            return 0;
        link->flags ^= 0xc0;
    }
    if (link->fd >= 0 && au_send(link, data, count, ready))
        au_close(link);
    return !link->mirror;
}
