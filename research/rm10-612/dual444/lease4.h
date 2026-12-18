// SPDX-License-Identifier: GPL-2.0
#pragma once
#include <sys/stat.h>
#include <sys/un.h>

// au_demand() performs a second lookup of hdmi.lease. That lookup can
// pick a different inode from the one just authorized. Validate the socket
// of this exact observation. au_begin() still checks the peer on connect.
static inline const char *lease4(struct stat *st, const ino_t *expected) {
    if (!au_recent(st))
        return "lease-expired";
    if (expected && st->st_ino != *expected)
        return "lease-changed";
    if (st->st_nlink != 1 || (st->st_mode & 077))
        return "lease-permissions";
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    return au_address(st->st_ino, &addr) ? NULL : "socket-unavailable";
}
