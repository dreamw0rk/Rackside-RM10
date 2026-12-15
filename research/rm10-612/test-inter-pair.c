// SPDX-License-Identifier: GPL-2.0
// Generate restricted P headers independently of the adapter. CABAC is opaque.
#include "inter-pair.h"
#include <assert.h>
#include <stdio.h>

static void bits(uint8_t *p, unsigned *pos, unsigned v, unsigned n) {
    while (n--) {
        p[*pos / 8] |= ((v >> n) & 1) << (7 - *pos % 8);
        (*pos)++;
    }
}
static size_t sample(uint8_t *p, unsigned poc, unsigned z) {
    memset(p, 0, 32);
    p[3] = 1;
    p[4] = 2;
    p[5] = 1;
    unsigned pos = 48;
    bits(p, &pos, 26, 5);
    bits(p, &pos, poc, 16);
    bits(p, &pos, 0xbeb, 14);
    bits(p, &pos, 1u << z, 2 * z + 1);
    bits(p, &pos, 1, 1);
    size_t n = (pos + 7) / 8;
    memset(p + n, 0x8d, 6);
    return n + 6;
}
int main(void) {
    uint8_t a[32], b[32];
    struct inter_parts p;
    for (unsigned poc = 1; poc < 60; poc++)
        for (unsigned z = 0; z <= 5; z++) {
            size_t na = sample(a, poc, 5 - z), nb = sample(b, poc, z);
            size_t n = inter_pair(&p, 64, a, na, b, nb, poc);
            assert(n > na + nb && n <= na + nb + 2);
            assert(!inter_pair(&p, n - 1, a, na, b, nb, poc));
            assert(inter_pair(&p, n, a, na, b, nb, poc) == n);
            assert(p.idr.vec[0].iov_base == a && p.idr.vec[0].iov_len == na);
            assert(p.idr.vec[2].iov_base == b + nb - 6 && p.idr.vec[2].iov_len == 6);
            assert(!p.idr.vec[3].iov_len);
            const uint8_t *h = p.head + 6;
            assert(!idr_bit(h, 0) && idr_bit(h, 1));
            unsigned address = 0;
            for (unsigned j = 2; j < 14; j++)
                address = 2 * address + idr_bit(h, j);
            assert(address == 1008);
            for (unsigned j = 2; j <= 36 + 2 * z; j++)
                assert(idr_bit(b + 6, j) == idr_bit(h, 12 + j));
            for (size_t l = 0; l <= nb - 6; l++)
                assert(!inter_pair(&p, 64, a, na, b, l, poc));
            assert(!inter_pair(&p, 64, a, na, b, nb, 0));
            assert(!inter_pair(&p, 64, a, na, b, nb, poc + 1));
            b[8] ^= 8;
            assert(!inter_pair(&p, 64, a, na, b, nb, poc));
            b[8] ^= 8;
            memcpy(b + nb, sc, 4);
            assert(!inter_pair(&p, 64, a, na, b, nb + 4, poc));
        }
    puts("P headers, all GOP positions, capacity, malformed input OK");
}
