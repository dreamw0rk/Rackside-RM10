// Linux standalone test. Run in a fresh temporary directory.
#define _GNU_SOURCE
#define ML_STATE "./"
#include "../direct-au.h"
#include <assert.h>
#include <stdlib.h>

int main(void) {
    umask(0077);
    int lease = open(ML_LEASE, O_WRONLY | O_CREAT | O_EXCL, 0600);
    uint32_t kbps = 20000;
    assert(lease >= 0 && write(lease, &kbps, 4) == 4);
    struct stat st;
    assert(au_recent(&st) && !au_demand());
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    assert(!au_address(st.st_ino, &addr));
    int server = socket(AF_UNIX, SOCK_STREAM, 0);
    assert(!bind(server, (struct sockaddr *)&addr, sizeof(addr)));
    assert(!listen(server, 1));
    assert(!chmod(addr.sun_path, 0660) && !au_demand());
    assert(!chmod(addr.sun_path, 0600) && au_demand());
    AuLink link = {.enabled = 1, .fd = -1};
    int key = 0;
    au_begin(&link, st.st_ino, &key, 1234, 2304, 1440);
    assert(key && link.fd >= 0);
    int fd = accept(server, NULL, NULL);
    const unsigned char data[] = {0, 0, 0, 1, 0x26, 1, 2, 3, 4};
    unsigned char wire[13 + sizeof(data)];
    assert(au_packet(&link, data, sizeof(data)) == 1);
    assert(recv(fd, wire, sizeof(wire), MSG_WAITALL) == sizeof(wire));
    uint32_t n;
    uint64_t stamp;
    memcpy(&n, wire, 4);
    memcpy(&stamp, wire + 4, 8);
    assert(n == sizeof(data) && stamp == 1234 && wire[12] == 5);
    assert(!memcmp(data, wire + 13, n));
    key = 0;
    au_begin(&link, st.st_ino, &key, 2345, 2304, 1440);
    assert(!key);
    assert(write(fd, "I", 1) == 1);
    au_begin(&link, st.st_ino, &key, 3456, 2304, 1440);
    assert(key);
    link.mirror = 1;
    assert(!au_packet(&link, data, sizeof(data)));
    assert(recv(fd, wire, sizeof(wire), MSG_WAITALL) == sizeof(wire));
    assert(!memcmp(data, wire + 13, n));
    // An unread partial frame must close the stream and force an IDR on recovery.
    static unsigned char big[8 << 20];
    int limit = 4096;
    assert(!setsockopt(link.fd, SOL_SOCKET, SO_SNDBUF, &limit, sizeof(limit)));
    assert(!au_packet(&link, big, sizeof(big)));
    assert(link.fd < 0);
    close(fd);
    key = 0;
    au_begin(&link, st.st_ino, &key, 4567, 2304, 1440);
    assert(key && link.fd >= 0);
    fd = accept(server, NULL, NULL);
    assert(fd >= 0);
    close(fd);
    assert(!au_packet(&link, data, sizeof(data)) && link.fd < 0);
    close(server);
    struct timespec expired[2] = {{1, 0}, {1, 0}};
    assert(!futimens(lease, expired) && !au_demand());
    close(lease);
    assert(!unlink(addr.sun_path) && !unlink(ML_LEASE));
    return 0;
}
