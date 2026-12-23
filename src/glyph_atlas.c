#include "glyph_atlas.h"
#include "color.h"

#include <assert.h>
#include <string.h>

/* About as many columns as rows. */
static uint32_t
GlyphAtlasColumns(uint32_t tiles)
{
    uint32_t columns = 1;

    while ((uint64_t)columns * columns < tiles) {
        columns++;
    }
    return columns;
}

static size_t
GlyphAtlasMemory(glyph_atlas_params params)
{
    uint32_t columns = GlyphAtlasColumns(params.tiles);
    uint64_t width = (uint64_t)columns * params.tile_w;
    uint64_t height = ((uint64_t)params.tiles + columns - 1) / columns * params.tile_h;

    if (width > UINT16_MAX || height > UINT16_MAX || width * height * params.pixel_size > GLYPH_ATLAS_MAX_BYTES) {
        return SIZE_MAX;
    }
    return sizeof(glyph_atlas) + width * height * params.pixel_size;
}

static glyph_atlas *
GlyphAtlasPlaceInMemory(glyph_atlas_params params, void *memory)
{
    glyph_atlas *a = memory;

    assert(params.tiles && params.tile_w && params.tile_h);
    assert(params.pixel_size == 1 || params.pixel_size == 4);
    a->pixel_size = params.pixel_size;
    a->tile_w = params.tile_w;
    a->tile_h = params.tile_h;
    a->columns = GlyphAtlasColumns(params.tiles);
    a->width = a->columns * params.tile_w;
    a->height = (params.tiles + a->columns - 1) / a->columns * params.tile_h;
    return a;
}

static inline void
GlyphAtlasTile(const glyph_atlas *a, uint32_t tile, uint32_t *x, uint32_t *y)
{
    *x = tile % a->columns * a->tile_w;
    *y = tile / a->columns * a->tile_h;
    assert(*y < a->height);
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

    assert(w <= a->tile_w && h <= a->tile_h && w <= src_w);
    for (uint32_t row = 0; row < h; row++, dst += stride) {
        const uint8_t *line = src + (size_t)row * src_w * a->pixel_size;

        if (a->pixel_size == 1) {
            memcpy(dst, line, w);
            continue;
        }
        for (uint32_t col = 0; col < w; col++) {
            uint32_t px = ColorPackBytes(line + col * 4);

            memcpy(dst + col * 4, &px, 4);
        }
    }
}
