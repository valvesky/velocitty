#include "glyph_cache.h"

#include <stdlib.h>
#include <string.h>

static inline __attribute__((always_inline)) uint32_t
GlyphCacheBucket(const glyph_cache *c, uint64_t key)
{
    return (uint32_t)((key * 0x9E3779B97F4A7C15ull) >> c->bucket_shift);
}

static inline __attribute__((always_inline)) void
GlyphCacheUnlink(glyph_cache *c, uint32_t i)
{
    glyph_cache_entry *e = &c->entries[i];

    c->entries[e->lru_prev].lru_next = e->lru_next;
    c->entries[e->lru_next].lru_prev = e->lru_prev;
}

static inline __attribute__((always_inline)) void
GlyphCachePrepend(glyph_cache *c, uint32_t i)
{
    glyph_cache_entry *sentinel = &c->entries[0];

    c->entries[i].lru_prev = 0;
    c->entries[i].lru_next = sentinel->lru_next;
    c->entries[sentinel->lru_next].lru_prev = i;
    sentinel->lru_next = i;
}

static int
GlyphCacheInit(glyph_cache *c, uint32_t allocated)
{
    uint32_t buckets = 1, bits = 0;

    memset(c, 0, sizeof *c);
    if (!allocated || allocated > (1u << 30)) {
        return -1;
    }
    while (buckets < allocated * 2) {
        buckets <<= 1;
        bits++;
    }
    c->entries = malloc(((size_t)allocated + 1) * sizeof *c->entries);
    c->buckets = malloc((size_t)buckets * sizeof *c->buckets);
    if (!c->entries || !c->buckets) {
        GlyphCacheFree(c);
        return -1;
    }
    c->bucket_shift = 64 - bits;
    c->allocated = allocated;
    GlyphCacheReset(c, allocated);
    return 0;
}

static void
GlyphCacheFree(glyph_cache *c)
{
    free(c->entries);
    free(c->buckets);
    memset(c, 0, sizeof *c);
}

static void
GlyphCacheReset(glyph_cache *c, uint32_t capacity)
{
    c->capacity = capacity < c->allocated ? capacity : c->allocated;
    c->used = 0;
    c->entries[0] = (glyph_cache_entry){ 0 };
    memset(c->buckets, 0, ((size_t)1 << (64 - c->bucket_shift)) * sizeof *c->buckets);
}

static inline uint32_t
GlyphCacheFind(const glyph_cache *c, uint64_t key)
{
    uint32_t i = c->buckets[GlyphCacheBucket(c, key)];

    while (i && c->entries[i].key != key) {
        i = c->entries[i].next_same_hash;
    }
    return i;
}

static inline uint32_t
GlyphCacheLookup(glyph_cache *c, uint64_t key)
{
    uint32_t i = GlyphCacheFind(c, key);

    if (i && c->entries[0].lru_next != i) {
        GlyphCacheUnlink(c, i);
        GlyphCachePrepend(c, i);
    }
    return i;
}

static void
GlyphCacheUnhash(glyph_cache *c, uint32_t i)
{
    uint32_t *link = &c->buckets[GlyphCacheBucket(c, c->entries[i].key)];

    while (*link != i) {
        link = &c->entries[*link].next_same_hash;
    }
    *link = c->entries[i].next_same_hash;
}

static uint32_t
GlyphCacheInsert(glyph_cache *c, uint64_t key)
{
    uint32_t i = GlyphCacheLookup(c, key), bucket;

    if (i || !c->capacity) {
        return i;
    }
    if (c->used < c->capacity) {
        i = ++c->used;
    } else {
        i = c->entries[0].lru_prev;
        GlyphCacheUnlink(c, i);
        GlyphCacheUnhash(c, i);
    }
    bucket = GlyphCacheBucket(c, key);
    c->entries[i].key = key;
    c->entries[i].next_same_hash = c->buckets[bucket];
    c->buckets[bucket] = i;
    GlyphCachePrepend(c, i);
    return i;
}
