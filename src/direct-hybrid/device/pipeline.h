#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct Pipeline Pipeline;
enum { MAX_ACCESS = 8 << 20 };
Pipeline *hy_create(int width, int height);
void hy_free(Pipeline *s);
// One ordered Direct message without its WebSocket header, or zero if unchanged.
int hy_frame(Pipeline *s, const uint8_t *data, size_t length, int stride, int fd,
             uint64_t now_us, int request, uint8_t *out, int *key, int *imported);
