#include "glyph_atlas.h"

#include <stdlib.h>
#include <string.h>

static void
GlyphAtlasInit(glyph_atlas *a, uint32_t pixel_size)
{
    memset(a, 0, sizeof *a);
    a->pixel_size = pixel_size;
}

static void
GlyphAtlasFree(glyph_atlas *a)
{
    free(a->pixels);
    GlyphAtlasInit(a, a->pixel_size);
}

static bool
GlyphAtlasLayout(glyph_atlas *a, uint32_t tile_w, uint32_t tile_h, uint32_t tiles)
{
    uint32_t columns = 1, rows;
    uint64_t bytes;

    if (!tile_w || !tile_h || !tiles) {
        return false;
    }
    while ((uint64_t)columns * columns < tiles) {
        columns++;
    }
    rows = (tiles + columns - 1) / columns;
    bytes = (uint64_t)columns * tile_w * rows * tile_h * a->pixel_size;
    if ((uint64_t)columns * tile_w > UINT16_MAX || (uint64_t)rows * tile_h > UINT16_MAX || bytes > SIZE_MAX) {
        return false;
    }
    if (bytes > a->cap) {
        uint8_t *p = malloc((size_t)bytes);

        if (!p) {
            return false;
        }
        free(a->pixels);
        a->pixels = p;
        a->cap = (size_t)bytes;
    }
    a->tile_w = tile_w;
    a->tile_h = tile_h;
    a->columns = columns;
    a->tile_count = columns * rows;
    a->width = columns * tile_w;
    a->height = rows * tile_h;
    return true;
}

static inline void
GlyphAtlasTile(const glyph_atlas *a, uint32_t tile, uint32_t *x, uint32_t *y)
{
    *x = tile % a->columns * a->tile_w;
    *y = tile / a->columns * a->tile_h;
}

static inline uint8_t *
GlyphAtlasTilePixels(glyph_atlas *a, uint32_t tile)
{
    uint32_t x, y;

    GlyphAtlasTile(a, tile, &x, &y);
    return a->pixels + ((size_t)y * a->width + x) * a->pixel_size;
}

static void
GlyphAtlasStore(glyph_atlas *a, uint32_t tile, const uint8_t *src, uint32_t src_w, uint32_t w, uint32_t h)
{
    uint8_t *dst = GlyphAtlasTilePixels(a, tile);
    size_t stride = (size_t)a->width * a->pixel_size;

    for (uint32_t row = 0; row < h; row++, dst += stride) {
        const uint8_t *line = src + (size_t)row * src_w * a->pixel_size;

        if (a->pixel_size == 1) {
            memcpy(dst, line, w);
            continue;
        }
        for (uint32_t col = 0; col < w; col++) {
            const uint8_t *p = line + col * 4;
            uint32_t px = (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];

            memcpy(dst + col * 4, &px, 4);
        }
    }
}
