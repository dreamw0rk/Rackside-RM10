// SPDX-License-Identifier: GPL-2.0
#include <assert.h>
#include <stddef.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <string.h>

static unsigned reads, sockets;
static struct stat current = {.st_ino=17, .st_nlink=1, .st_mode=0600};
static int fresh=1, available=1;
static ino_t observed;
static int au_recent(struct stat *out) {
    *out = current;
    ++reads;
    return fresh;
}
static int au_address(ino_t ino, struct sockaddr_un *addr) {
    ++sockets;
    assert(addr->sun_family == AF_UNIX);
    observed=ino;
    return available;
}
#include "lease4.h"
int main(void) {
    struct stat st;
    assert(!lease4(&st, NULL) && reads==1 && sockets==1 && observed==17);
    ino_t want=st.st_ino;
    assert(!lease4(&st,&want) && reads==2 && sockets==2 && observed==want);
    current.st_ino++;
    assert(!strcmp(lease4(&st,&want),"lease-changed") && sockets==2);
    current.st_ino=want;
    current.st_mode=0640;
    assert(!strcmp(lease4(&st,&want),"lease-permissions") && sockets==2);
    current.st_mode=0600;
    current.st_nlink=2;
    assert(!strcmp(lease4(&st,&want),"lease-permissions") && sockets==2);
    current.st_nlink=1;
    fresh=0;
    assert(!strcmp(lease4(&st,&want),"lease-expired") && sockets==2);
    fresh=1;
    available=0;
    assert(!strcmp(lease4(&st,&want),"socket-unavailable") && sockets==3 && reads==7);
    return 0;
}
