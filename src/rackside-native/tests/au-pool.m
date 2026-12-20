// SPDX-License-Identifier: GPL-3.0-or-later
#import "../AUBufferPool.h"
#include "../Annex.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    @autoreleasepool {
        RNAUPool *pool = [RNAUPool new];
        assert(![pool acquire:0]);
        assert(![pool acquire:(8u << 20) + 1]);

        // 1. Steady-state reuse: 1000 frames -> allocs == 1, reuses == 999.
        for (int i = 0; i < 1000; i++) {
            RNAUBuffer *b = [pool acquire:24576];
            assert(b && b->bytes && b->capacity == RNAUPoolMinAlloc);
            b->bytes[0] = (uint8_t)i;
            CMBlockBufferRef block = rnCreateBlockBuffer(b, 24576, 0, 24576);
            assert(block);
            CFRelease(block);
        }
        assert(atomic_load(&pool->acquires) == 1000);
        assert(atomic_load(&pool->allocs) == 1);
        assert(atomic_load(&pool->reuses) == 999);

        // 2. Dynamic growth on large IDR (200 KiB), then reuse for smaller P-frame.
        RNAUBuffer *big = [pool acquire:200 * 1024];
        assert(big && big->capacity == 200 * 1024);
        assert(atomic_load(&pool->allocs) == 2);
        [pool recycle:big];
        big = nil;

        RNAUBuffer *small = [pool acquire:16 * 1024];
        assert(small && small->capacity == RNAUPoolMinAlloc);
        RNAUBuffer *big2 = [pool acquire:190 * 1024];
        assert(big2 && big2->capacity == 200 * 1024);
        assert(atomic_load(&pool->allocs) == 2);
        [pool recycle:small];
        [pool recycle:big2];
        small = nil;
        big2 = nil;

        // 3. Oversize (> 1 MiB) allocation works but is NOT retained.
        uint64_t beforeAllocs = atomic_load(&pool->allocs);
        RNAUBuffer *huge = [pool acquire:(1u << 20) + 4096];
        assert(huge && huge->capacity == (1u << 20) + 4096);
        assert(atomic_load(&pool->allocs) == beforeAllocs + 1);
        [pool recycle:huge];
        huge = nil;
        RNAUBuffer *huge2 = [pool acquire:(1u << 20) + 4096];
        assert(huge2 && huge2->capacity == (1u << 20) + 4096);
        assert(atomic_load(&pool->allocs) == beforeAllocs + 2);
        [pool recycle:huge2];
        huge2 = nil;

        // 4. Error-path recycling in rnCreateBlockBuffer (bounds errors must recycle).
        RNAUBuffer *errBuf = [pool acquire:4096];
        assert(errBuf);
        uint64_t beforeReuses = atomic_load(&pool->reuses);
        uint64_t errAllocs = atomic_load(&pool->allocs);
        assert(!rnCreateBlockBuffer(errBuf, 0, 0, 0));
        errBuf = [pool acquire:4096];
        assert(errBuf && atomic_load(&pool->reuses) == beforeReuses + 1 && atomic_load(&pool->allocs) == errAllocs);
        assert(!rnCreateBlockBuffer(errBuf, 4096, 3000, 2000));
        errBuf = [pool acquire:4096];
        assert(errBuf && atomic_load(&pool->reuses) == beforeReuses + 2 && atomic_load(&pool->allocs) == errAllocs);
        assert(!rnCreateBlockBuffer(errBuf, errBuf->capacity + 1, 0, 1));
        errBuf = [pool acquire:4096];
        assert(errBuf && atomic_load(&pool->reuses) == beforeReuses + 3 && atomic_load(&pool->allocs) == errAllocs);
        [pool recycle:errBuf];
        errBuf = nil;

        // 5. packAUBuffer non-compact packing bit-exactness across 256 cases.
        uint8_t src[8192], dst[8192], expected[8192];
        for (unsigned test = 0; test < 256; test++) {
            size_t n = 0, out = 0;
            for (int k = 0; k < 7; k++) {
                unsigned type = (unsigned[]){32, 33, 34, 1, 39, 1, 40}[k];
                size_t prefix = (test & (1u << k)) ? 3 : 4;
                memset(src + n, 0, prefix);
                n += prefix;
                src[n - 1] = 1;
                size_t len = 4 + (test + (unsigned)k) % 90;
                src[n] = (uint8_t)(type << 1);
                src[n + 1] = 1;
                memset(src + n + 2, k + 7, len - 2);
                if (type < 32) {
                    uint32_t be = htonl((uint32_t)len);
                    memcpy(expected + out, &be, 4);
                    out += 4;
                    memcpy(expected + out, src + n, len);
                    out += len;
                }
                n += len;
            }
            Nals a;
            assert(inspectAU(src, n, &a));
            assert(!a.compact && a.length == out);
            assert(packAUBuffer(src, n, &a, dst));
            assert(a.offset == 0 && !memcmp(dst, expected, out));
        }

        // 5b. Compact single-slice path via packAU + rnCreateBlockBuffer.
        {
            uint8_t sample[] = {0,0,0,1,0x26,1,0xaa,0xbb,0xcc,0xdd};
            RNAUBuffer *b = [pool acquire:sizeof(sample)];
            assert(b);
            memcpy(b->bytes, sample, sizeof(sample));
            Nals a;
            assert(inspectAU(b->bytes, sizeof(sample), &a) && a.compact && a.slices == 1);
            assert(packAU(b->bytes, sizeof(sample), &a) == b->bytes);
            CMBlockBufferRef block = rnCreateBlockBuffer(b, sizeof(sample), a.offset, a.length);
            assert(block);
            uint8_t out[10] = {0};
            assert(CMBlockBufferCopyDataBytes(block, 0, a.length, out) == noErr);
            assert(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 6 && out[4] == 0x26);
            CFRelease(block);
        }

        // 6. Pool release while a CMBlockBuffer is still alive must not crash or leak.
        CMBlockBufferRef orphan = NULL;
        @autoreleasepool {
            RNAUPool *tempPool = [RNAUPool new];
            RNAUBuffer *b = [tempPool acquire:16384];
            assert(b);
            memset(b->bytes, 0x42, 16384);
            orphan = rnCreateBlockBuffer(b, 16384, 0, 16384);
            assert(orphan);
            // tempPool drops out of scope here while orphan still holds b.
        }
        uint8_t check[16] = {0};
        assert(CMBlockBufferCopyDataBytes(orphan, 100, sizeof(check), check) == noErr);
        for (size_t i = 0; i < sizeof(check); i++) assert(check[i] == 0x42);
        CFRelease(orphan);
    }
    puts("AUBufferPool and packAUBuffer OK");
    return 0;
}
