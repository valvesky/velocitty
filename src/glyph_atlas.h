#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t *pixels;
    size_t   cap;
    uint32_t width;
    uint32_t height;
    uint32_t pixel_size;
    uint32_t tile_w;
    uint32_t tile_h;
    uint32_t columns;
    uint32_t tile_count;
} glyph_atlas;

static void GlyphAtlasInit(glyph_atlas *a, uint32_t pixel_size);
static void GlyphAtlasFree(glyph_atlas *a);
static bool GlyphAtlasLayout(glyph_atlas *a, uint32_t tile_w, uint32_t tile_h, uint32_t tiles);
static void GlyphAtlasTile(const glyph_atlas *a, uint32_t tile, uint32_t *x, uint32_t *y);
static uint8_t *GlyphAtlasTilePixels(glyph_atlas *a, uint32_t tile);
static void GlyphAtlasStore(glyph_atlas *a, uint32_t tile, const uint8_t *src, uint32_t src_w, uint32_t w, uint32_t h);
