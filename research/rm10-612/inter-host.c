// SPDX-License-Identifier: GPL-2.0
// Shared host adapter for the synthetic decoder oracle.
#include "inter-pair.h"
int rm10_join(void *blob, size_t cap, const uint8_t *a, size_t na, const uint8_t *b, size_t nb,
              unsigned poc) {
    struct inter_parts p;
    size_t n = inter_pair(&p, cap, a, na, b, nb, poc);
    if (!n || n > 4976640)
        return 0;
    uint8_t *out = blob;
    for (int i = 0; i < 4; i++) {
        struct iovec v = p.idr.vec[i];
        if (v.iov_len)
            memcpy(out, v.iov_base, v.iov_len);
        out += v.iov_len;
    }
    return (int)n;
}
