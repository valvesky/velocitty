#pragma once
/*
Slots for glyphs, by key. A new key takes the slot that was used longest ago.
*/
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t capacity;
} glyph_cache_params;

typedef struct {
    uint64_t key;
    uint32_t next_same_hash;
    uint32_t lru_prev;
    uint32_t lru_next;
} glyph_cache_entry;

typedef struct {
    uint32_t          capacity;
    uint32_t          used;
    uint32_t          bucket_shift;
    uint32_t         *buckets;
    glyph_cache_entry entries[]; /* 0 is the ends of the LRU list */
} glyph_cache;

static size_t GlyphCacheMemory(glyph_cache_params params);
static glyph_cache *GlyphCachePlaceInMemory(glyph_cache_params params, void *memory);

/* The slot of key, from 1 to capacity. Lookup gives 0 if it has none. */
static uint32_t GlyphCacheLookup(glyph_cache *c, uint64_t key);
static uint32_t GlyphCacheInsert(glyph_cache *c, uint64_t key);
