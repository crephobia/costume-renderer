#pragma once
#include <stdlib.h>
#include <string.h>

// everything a skin needs is freed together once its pictures are written
typedef struct Block {
    struct Block *next;
} Block;
typedef struct {
    Block *blocks;
    float *shadow_maps[100];
} Pool;

static void *pool_alloc(Pool *pool, size_t size, int clear)
{
    Block *block = clear ? calloc(1, size + 64) : malloc(size + 64);
    if (!block) exit(3);
    block->next = pool->blocks;
    pool->blocks = block;
    return (char *)block + 32;
}

#define NEW(pool, type, count) ((type *)pool_alloc(pool, sizeof(type) * (size_t)(count), 1))
#define NEW_RAW(pool, type, count) ((type *)pool_alloc(pool, sizeof(type) * (size_t)(count), 0))

static void *pool_grow(Pool *pool, void *old, int *capacity, int needed, size_t item_size)
{
    if (needed <= *capacity) return old;
    int larger = needed > *capacity * 2 + 256 ? needed : *capacity * 2 + 256;
    void *grown = pool_alloc(pool, larger * item_size, 1);
    if (old) memcpy(grown, old, *capacity * item_size);
    *capacity = larger;
    return grown;
}

static void pool_free(Pool *pool)
{
    while (pool->blocks) {
        Block *next = pool->blocks->next;
        free(pool->blocks);
        pool->blocks = next;
    }
}
