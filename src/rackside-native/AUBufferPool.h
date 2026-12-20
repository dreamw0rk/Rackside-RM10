// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <CoreMedia/CMBlockBuffer.h>
#import <Foundation/Foundation.h>
#include <stdatomic.h>
#include <stdlib.h>

enum {
    RNAUPoolMaxItems = 4,
    RNAUPoolMinAlloc = 65536,
    RNAUPoolMaxRetain = 1u << 20,
    RNAUPoolMaxAlloc = 8u << 20,
};

@class RNAUPool;

@interface RNAUBuffer : NSObject {
@public
    uint8_t *bytes;
    size_t capacity;
@package
    __weak RNAUPool *_pool;
}
- (void)recycle;
@end

@interface RNAUPool : NSObject {
@public
    atomic_uint_fast64_t acquires;
    atomic_uint_fast64_t reuses;
    atomic_uint_fast64_t allocs;
@private
    NSMutableArray<RNAUBuffer *> *_free;
}
- (RNAUBuffer *)acquire:(size_t)size;
- (void)recycle:(RNAUBuffer *)buf;
@end

@implementation RNAUBuffer
- (void)recycle {
    RNAUPool *pool = _pool;
    if (pool) [pool recycle:self];
}
- (void)dealloc {
    free(bytes);
}
@end

@implementation RNAUPool
- (instancetype)init {
    if (!(self = [super init])) return nil;
    _free = [NSMutableArray arrayWithCapacity:RNAUPoolMaxItems];
    atomic_init(&acquires, 0);
    atomic_init(&reuses, 0);
    atomic_init(&allocs, 0);
    return self;
}
- (RNAUBuffer *)acquire:(size_t)size {
    if (!size || size > RNAUPoolMaxAlloc) return nil;
    size_t need = size < RNAUPoolMinAlloc ? RNAUPoolMinAlloc : ((size + 4095u) & ~(size_t)4095u);
    atomic_fetch_add_explicit(&acquires, 1, memory_order_relaxed);
    @synchronized(self) {
        NSUInteger best = NSNotFound;
        size_t bestCap = SIZE_MAX;
        for (NSUInteger i = 0; i < _free.count; i++) {
            RNAUBuffer *item = _free[i];
            if (item->capacity >= need && item->capacity < bestCap) {
                best = i;
                bestCap = item->capacity;
            }
        }
        if (best != NSNotFound) {
            RNAUBuffer *item = _free[best];
            [_free removeObjectAtIndex:best];
            atomic_fetch_add_explicit(&reuses, 1, memory_order_relaxed);
            return item;
        }
    }
    uint8_t *mem = malloc(need);
    if (!mem) return nil;
    RNAUBuffer *buf = [RNAUBuffer new];
    buf->bytes = mem;
    buf->capacity = need;
    buf->_pool = self;
    atomic_fetch_add_explicit(&allocs, 1, memory_order_relaxed);
    return buf;
}
- (void)recycle:(RNAUBuffer *)buf {
    if (!buf || !buf->bytes || buf->capacity > RNAUPoolMaxRetain) return;
    @synchronized(self) {
        if (_free.count < RNAUPoolMaxItems) [_free addObject:buf];
    }
}
@end

static void rnFreeAUBuffer(void *refCon, void *doomedMemoryBlock, size_t sizeInBytes) {
    (void)doomedMemoryBlock;
    (void)sizeInBytes;
    if (!refCon) return;
    RNAUBuffer *buf = (__bridge_transfer RNAUBuffer *)refCon;
    [buf recycle];
}

static inline CMBlockBufferRef rnCreateBlockBuffer(RNAUBuffer *buf, size_t blockLength,
                                                   size_t offset, size_t used) {
    if (!buf || !buf->bytes || !blockLength || blockLength > buf->capacity ||
        offset > blockLength || used > blockLength - offset) {
        [buf recycle];
        return NULL;
    }
    CMBlockBufferCustomBlockSource src = {
        .version = kCMBlockBufferCustomBlockSourceVersion,
        .AllocateBlock = NULL,
        .FreeBlock = rnFreeAUBuffer,
        .refCon = (__bridge_retained void *)buf,
    };
    CMBlockBufferRef block = NULL;
    OSStatus st = CMBlockBufferCreateWithMemoryBlock(
        NULL, buf->bytes, blockLength, kCFAllocatorNull, &src, offset, used, 0, &block);
    if (st != noErr || !block) {
        RNAUBuffer *returned = (__bridge_transfer RNAUBuffer *)src.refCon;
        [returned recycle];
        return NULL;
    }
    return block;
}
