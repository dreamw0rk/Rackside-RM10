// SPDX-License-Identifier: GPL-3.0-or-later
// Mirror decoded-unit structure, not pixels, into an anonymous pipe.
// Only the opt-in test receiver is built with this hook.
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
static int metal_fd = -1;
int metal_sink(int fd) {
  struct stat st;
  if (fd >= 0 && (fstat(fd, &st) || !S_ISFIFO(st.st_mode))) return -1;
  metal_fd = fd;
  return 0;
}
static int write_chunk(const void *p, size_t bytes) {
  while (bytes) {
    ssize_t n = write(metal_fd, p, bytes);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) return -1;
    bytes -= (size_t)n;
    p = (const char *)p + n;
  }
  return 0;
}
static int metal_forward(PDECODE_UNIT d) {
  uint32_t count = 0, size = 0;
  for (PLENTRY l = d->bufferList; l; l = l->next) {
    if (l->length < 1 || l->length > d->fullLength - size ||
        (unsigned)l->bufferType > 3 || ++count > 8192) return DR_NEED_IDR;
    size += l->length;
  }
  uint32_t h[] = {d->frameNumber, d->frameType, (uint32_t)(d->presentationTimeUs / 1000), count, size};
  if (size != d->fullLength || write_chunk(h, sizeof(h))) return DR_NEED_IDR;
  for (PLENTRY l = d->bufferList; l; l = l->next) {
    uint32_t e[] = {l->bufferType, l->length};
    if (write_chunk(e, sizeof(e)) || write_chunk(l->data, l->length)) return DR_NEED_IDR;
  }
  return DR_OK;
}
