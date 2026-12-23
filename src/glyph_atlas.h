#pragma once
/*
One picture made of tiles, each with room for a glyph.
*/
#include <stddef.h>
#include <stdint.h>

#define GLYPH_ATLAS_MAX_BYTES (512u << 20)

typedef struct {
    uint32_t pixel_size;
    uint32_t tile_w;
    uint32_t tile_h;
    uint32_t tiles;
} glyph_atlas_params;

typedef struct {
    uint32_t pixel_size;
    uint32_t tile_w;
    uint32_t tile_h;
    uint32_t columns;
    uint32_t width;
    uint32_t height;
    uint8_t  pixels[];
} glyph_atlas;

/* SIZE_MAX if the atlas would be too large. */
static size_t GlyphAtlasMemory(glyph_atlas_params params);
static glyph_atlas *GlyphAtlasPlaceInMemory(glyph_atlas_params params, void *memory);
static void GlyphAtlasTile(const glyph_atlas *a, uint32_t tile, uint32_t *x, uint32_t *y);
static uint8_t *GlyphAtlasTilePixels(glyph_atlas *a, uint32_t tile);
static void GlyphAtlasStore(glyph_atlas *a, uint32_t tile, const uint8_t *src, uint32_t src_w, uint32_t w, uint32_t h);
