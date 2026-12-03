#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <string.h>

/* Zig keeps the font info in storage of its own (truetype.zig `info_cap`). */
size_t zt_stb_info_size(void) { return sizeof(stbtt_fontinfo); }
size_t zt_stb_info_align(void) { return _Alignof(stbtt_fontinfo); }

int zt_stb_init(void *storage, const unsigned char *data, int len, int offset) {
    stbtt_fontinfo *info;
    if (storage == NULL || data == NULL || offset < 0 || offset > len - 12) return 0;
    memset(storage, 0, sizeof(stbtt_fontinfo));
    info = (stbtt_fontinfo *)storage;
    return stbtt_InitFont(info, data, offset);
}

int zt_stb_find_glyph(const void *storage, int codepoint) {
    const stbtt_fontinfo *info = (const stbtt_fontinfo *)storage;
    return stbtt_FindGlyphIndex(info, codepoint);
}

void zt_stb_glyph_box(const void *storage, int glyph, float size_px, int *x0, int *y0, int *x1, int *y1) {
    const stbtt_fontinfo *info = (const stbtt_fontinfo *)storage;
    const float scale = stbtt_ScaleForMappingEmToPixels(info, size_px);
    stbtt_GetGlyphBitmapBox(info, glyph, scale, scale, x0, y0, x1, y1);
}

void zt_stb_make_glyph(const void *storage, int glyph, float size_px, unsigned char *out, int w, int h) {
    const stbtt_fontinfo *info = (const stbtt_fontinfo *)storage;
    const float scale = stbtt_ScaleForMappingEmToPixels(info, size_px);
    stbtt_MakeGlyphBitmap(info, out, w, h, w, scale, scale, glyph);
}

int zt_stb_glyph_empty(const void *storage, int glyph) {
    const stbtt_fontinfo *info = (const stbtt_fontinfo *)storage;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (!stbtt_GetGlyphBox(info, glyph, &x0, &y0, &x1, &y1)) return 1;
    return x0 >= x1 || y0 >= y1;
}

void zt_stb_glyph_origin(const void *storage, int glyph, int *x, int *y) {
    const stbtt_fontinfo *info = (const stbtt_fontinfo *)storage;
    int x1 = 0, y1 = 0;
    *x = 0;
    *y = 0;
    if (stbtt_IsGlyphEmpty(info, glyph)) return;
    if (!stbtt_GetGlyphBox(info, glyph, x, y, &x1, &y1)) {
        *x = 0;
        *y = 0;
    }
}
