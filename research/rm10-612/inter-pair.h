// SPDX-License-Identifier: GPL-2.0
// Restricted MPP GOP 60. IDR parameter sets must pass idr_parts first.
// P slices are valid for this experiment only with the tested ROI policy.
#ifndef RM10_INTER_PAIR_H
#define RM10_INTER_PAIR_H
#include "idr-pair.h"
struct inter_parts {
    struct idr_parts idr;
    uint8_t head[14];
};
// The top can be sent separately only after it passes this same header check.
static inline unsigned inter_header(const uint8_t *p, size_t n, unsigned poc) {
    if (!poc || poc >= 60) return 0;
    if (n < 15 || memcmp(p, sc, 4) || p[4] != 2 || p[5] != 1 ||
        idr_start(p + 4, n - 4) != n - 4)
        return 0;
    p += 6;
    // TRAIL_R, first slice, PPS 0, P, 16-bit POC, exactly one negative
    // reference (-1), SAO, one L0 entry, CABAC init, 3 merge candidates.
    uint64_t header = 0;
    for (int j = 0; j < 35; j++)
        header = (header << 1) | idr_bit(p, j);
    if (header != ((26ULL << 30) | (poc << 14) | 0xbeb))
        return 0;
    unsigned z = 0;
    while (z < 6 && !idr_bit(p, 35 + z))
        z++;
    if (z == 6)
        return 0;
    unsigned end = 36 + 2 * z;
    if (n <= 6 + (end + 8) / 8 || !idr_bit(p, end))
        return 0;
    for (unsigned j = end + 1; j % 8; j++)
        if (idr_bit(p, j))
            return 0;
    return end;
}

static inline size_t inter_pair(struct inter_parts *parts, size_t cap, const uint8_t *a, size_t na,
                                const uint8_t *b, size_t nb, unsigned poc) {
    if (!poc)
        return idr_parts(&parts->idr, cap, a, na, b, nb);
    if (poc >= 60 || na > cap || nb > cap - na)
        return 0;
    unsigned end = inter_header(b, nb, poc);
    if (!end || !inter_header(a, na, poc)) return 0;
    unsigned stop = end + 12;
    unsigned skip = 6 + (end + 8) / 8;
    // No IRAP flag on P slices. Insert 12 bits immediately after PPS ID.
    size_t nh = 6 + (stop + 8) / 8;
    if (nh > sizeof(parts->head) || cap - na - nb < nh - skip)
        return 0;
    uint8_t *h = parts->head;
    memset(h, 0, nh);
    memcpy(h, b, 6);
    for (unsigned j = 0; j <= stop; j++) {
        unsigned bit = j == 0   ? 0
                       : j == 1 ? 1
                       : j < 14 ? (1008u >> (13 - j)) & 1
                                : idr_bit(b + 6, j - 12);
        h[6 + j / 8] |= bit << (7 - j % 8);
    }
    // Fail closed on any header needing emulation prevention. byte_alignment()
    // leaves a nonzero byte between the header and the original CABAC.
    for (size_t i = 8; i < nh; i++)
        if (!h[i - 2] && !h[i - 1] && h[i] <= 3)
            return 0;
    struct iovec *v = parts->idr.vec;
    v[0] = (struct iovec){(void *)a, na};
    v[1] = (struct iovec){h, nh};
    v[2] = (struct iovec){(void *)(b + skip), nb - skip};
    v[3] = (struct iovec){0};
    return na + nh + nb - skip;
}
#endif
