#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GLYPH_CACHE_NONE 0

typedef struct {
    uint64_t key;
    uint32_t next_same_hash;
    uint32_t lru_prev;
    uint32_t lru_next;
} glyph_cache_entry;

typedef struct {
    glyph_cache_entry *entries;
    uint32_t          *buckets;
    uint32_t           bucket_shift;
    uint32_t           allocated;
    uint32_t           capacity;
    uint32_t           used;
} glyph_cache;

static int GlyphCacheInit(glyph_cache *c, uint32_t allocated);
static void GlyphCacheFree(glyph_cache *c);
static void GlyphCacheReset(glyph_cache *c, uint32_t capacity);
static uint32_t GlyphCacheLookup(glyph_cache *c, uint64_t key);
static uint32_t GlyphCacheInsert(glyph_cache *c, uint64_t key);
