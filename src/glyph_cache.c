#include "glyph_cache.h"

#include <assert.h>

/* At least two for each entry. */
static uint32_t
GlyphCacheBucketBits(glyph_cache_params params)
{
    uint32_t bits = 1;

    while ((uint64_t)1 << bits < (uint64_t)params.capacity * 2) {
        bits++;
    }
    return bits;
}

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

static size_t
GlyphCacheMemory(glyph_cache_params params)
{
    return sizeof(glyph_cache) + ((size_t)params.capacity + 1) * sizeof(glyph_cache_entry) +
           ((size_t)1 << GlyphCacheBucketBits(params)) * sizeof(uint32_t);
}

static glyph_cache *
GlyphCachePlaceInMemory(glyph_cache_params params, void *memory)
{
    glyph_cache *c = memory;

    assert(params.capacity);
    c->capacity = params.capacity;
    c->bucket_shift = 64 - GlyphCacheBucketBits(params);
    c->buckets = (uint32_t *)(c->entries + params.capacity + 1);
    return c;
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
        assert(*link);
        link = &c->entries[*link].next_same_hash;
    }
    *link = c->entries[i].next_same_hash;
}

static uint32_t
GlyphCacheInsert(glyph_cache *c, uint64_t key)
{
    uint32_t i = GlyphCacheLookup(c, key), bucket;

    if (i) {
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
