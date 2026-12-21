#include "font.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static inline __attribute__((always_inline)) uint16_t
FontBe16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static inline __attribute__((always_inline)) uint32_t
FontBe32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static inline bool
FontSfntReadU16(sfnt_table t, size_t at, uint16_t *out)
{
    if (at > t.len || t.len - at < 2) {
        return false;
    }
    *out = FontBe16(t.ptr + at);
    return true;
}

static inline bool
FontSfntReadI16(sfnt_table t, size_t at, int16_t *out)
{
    uint16_t v;

    if (!FontSfntReadU16(t, at, &v)) {
        return false;
    }
    *out = (int16_t)v;
    return true;
}

static inline bool
FontSfntReadU32(sfnt_table t, size_t at, uint32_t *out)
{
    if (at > t.len || t.len - at < 4) {
        return false;
    }
    *out = FontBe32(t.ptr + at);
    return true;
}

static int16_t
FontClampI16(int64_t v)
{
    return (int16_t)(v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
}

static int16_t
FontSignedPixel(float v)
{
    float r = roundf(v);

    return (int16_t)(r > 32767.0f ? 32767 : r < -32768.0f ? -32768 : r);
}

static bool
FontSfntFindTable(const uint8_t *bytes, size_t len, size_t offset, const char tag[4], sfnt_table *out)
{
    sfnt_table all = { bytes, len };
    uint16_t n;
    size_t off = offset + 12;

    if (offset > len || len - offset < 12 || !FontSfntReadU16(all, offset + 4, &n)) {
        return false;
    }
    for (uint16_t i = 0; i < n; i++, off += 16) {
        uint32_t to, tl;

        if (off + 16 > len) {
            return false;
        }
        if (memcmp(bytes + off, tag, 4)) {
            continue;
        }
        to = FontBe32(bytes + off + 8);
        tl = FontBe32(bytes + off + 12);
        if (to > len || tl > len - to) {
            return false;
        }
        *out = (sfnt_table){ bytes + to, tl };
        return true;
    }
    return false;
}

static uint16_t
FontSfntCmapFmt4(sfnt_table t, uint32_t cp)
{
    uint16_t seg_x2, c16 = (uint16_t)cp;
    size_t seg_count, start_at, delta_at, range_at;

    if (cp > 0xFFFF || t.len < 16 || !FontSfntReadU16(t, 6, &seg_x2) || seg_x2 < 2 || seg_x2 % 2) {
        return 0;
    }
    seg_count = seg_x2 / 2;
    start_at = 14 + (size_t)seg_x2 + 2;
    delta_at = start_at + seg_x2;
    range_at = delta_at + seg_x2;
    if (range_at + seg_x2 > t.len) {
        return 0;
    }
    for (size_t s = 0; s < seg_count; s++) {
        uint16_t end, start, range, g;
        int16_t delta;

        if (!FontSfntReadU16(t, 14 + s * 2, &end)) {
            return 0;
        }
        if (c16 > end) {
            continue;
        }
        if (!FontSfntReadU16(t, start_at + s * 2, &start) || c16 < start || !FontSfntReadI16(t, delta_at + s * 2, &delta) ||
            !FontSfntReadU16(t, range_at + s * 2, &range)) {
            return 0;
        }
        if (!range) {
            return (uint16_t)(c16 + (uint16_t)delta);
        }
        if (!FontSfntReadU16(t, range_at + s * 2 + range + (size_t)(c16 - start) * 2, &g) || !g) {
            return 0;
        }
        return (uint16_t)(g + (uint16_t)delta);
    }
    return 0;
}

static uint16_t
FontSfntCmapFmt12(sfnt_table t, uint32_t cp)
{
    uint32_t n, lo = 0, hi;

    if (t.len < 16 || !FontSfntReadU32(t, 12, &n) || n > (t.len - 16) / 12) {
        return 0;
    }
    hi = n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const uint8_t *rec = t.ptr + 16 + (size_t)mid * 12;
        uint32_t start = FontBe32(rec), end = FontBe32(rec + 4), gid;

        if (cp < start) {
            hi = mid;
        } else if (cp > end) {
            lo = mid + 1;
        } else {
            gid = FontBe32(rec + 8);
            if (gid > 0xFFFF || cp - start > 0xFFFF - gid) {
                return 0;
            }
            return (uint16_t)(gid + (cp - start));
        }
    }
    return 0;
}

static uint16_t
FontSfntCmapLookup(sfnt_table cmap, uint32_t cp)
{
    uint16_t nsub, best = 0;

    if (cmap.len < 4 || !FontSfntReadU16(cmap, 2, &nsub)) {
        return 0;
    }
    for (uint16_t i = 0; i < nsub; i++) {
        size_t rec = 4 + (size_t)i * 8;
        uint16_t plat, enc, fmt, g;
        uint32_t off;
        sfnt_table sub;

        if (rec + 8 > cmap.len) {
            break;
        }
        plat = FontBe16(cmap.ptr + rec);
        enc = FontBe16(cmap.ptr + rec + 2);
        off = FontBe32(cmap.ptr + rec + 4);
        if (off >= cmap.len || !FontSfntReadU16(cmap, off, &fmt)) {
            continue;
        }
        sub = (sfnt_table){ cmap.ptr + off, cmap.len - off };
        g = fmt == 4 ? FontSfntCmapFmt4(sub, cp) : fmt == 12 ? FontSfntCmapFmt12(sub, cp) : 0;
        if (!g) {
            continue;
        }
        if ((plat == 0 && enc >= 4) || (plat == 3 && enc == 10)) {
            return g;
        }
        best = g;
    }
    return best;
}

static void
FontSfntDownsampleRgba(const uint8_t *src, uint32_t sw, uint32_t sh, uint8_t *dst, uint32_t dw, uint32_t dh)
{
    if (dw == sw && dh == sh) {
        memcpy(dst, src, (size_t)sw * sh * 4);
        return;
    }
    for (uint32_t y = 0; y < dh; y++) {
        uint32_t y0 = (uint32_t)((uint64_t)y * sh / dh), y1 = (uint32_t)((uint64_t)(y + 1) * sh / dh);

        y1 = y1 > y0 + 1 ? y1 : y0 + 1;
        for (uint32_t x = 0; x < dw; x++) {
            uint32_t x0 = (uint32_t)((uint64_t)x * sw / dw), x1 = (uint32_t)((uint64_t)(x + 1) * sw / dw);
            uint32_t sum[4] = { 0 }, n = 0;
            uint8_t *o = dst + ((size_t)y * dw + x) * 4;

            x1 = x1 > x0 + 1 ? x1 : x0 + 1;
            for (uint32_t sy = y0; sy < y1; sy++) {
                for (uint32_t sx = x0; sx < x1; sx++) {
                    const uint8_t *p = src + ((size_t)sy * sw + sx) * 4;

                    sum[0] += p[0];
                    sum[1] += p[1];
                    sum[2] += p[2];
                    sum[3] += p[3];
                    n++;
                }
            }
            for (int k = 0; k < 4; k++) {
                o[k] = (uint8_t)(n ? sum[k] / n : 0);
            }
        }
    }
}

static int
FontSfntScaleRgba(const uint8_t *src, uint32_t sw, uint32_t sh, float scale, rgba_image *out)
{
    float fw = roundf((float)sw * scale), fh = roundf((float)sh * scale);
    uint32_t dw, dh;

    fw = fw < 1 ? 1 : fw > FONT_MAX_COLOR_SIDE ? FONT_MAX_COLOR_SIDE : fw;
    fh = fh < 1 ? 1 : fh > FONT_MAX_COLOR_SIDE ? FONT_MAX_COLOR_SIDE : fh;
    dw = (uint32_t)fw;
    dh = (uint32_t)fh;
    out->pixels = malloc((size_t)dw * dh * 4);
    if (!out->pixels) {
        return FONT_OUT_OF_MEMORY;
    }
    FontSfntDownsampleRgba(src, sw, sh, out->pixels, dw, dh);
    out->width = (uint16_t)dw;
    out->height = (uint16_t)dh;
    return FONT_OK;
}

static bool
FontHMetricsParse(const uint8_t *bytes, size_t len, size_t offset, hmetrics *out)
{
    sfnt_table head, hhea, hmtx, maxp;

    if (!FontSfntFindTable(bytes, len, offset, "head", &head) || !FontSfntFindTable(bytes, len, offset, "hhea", &hhea) ||
        !FontSfntFindTable(bytes, len, offset, "hmtx", &hmtx) || !FontSfntFindTable(bytes, len, offset, "maxp", &maxp) ||
        head.len < 20 || hhea.len < 36 || maxp.len < 6) {
        return false;
    }
    *out = (hmetrics){
        .units_per_em = FontBe16(head.ptr + 18),
        .ascender = (int16_t)FontBe16(hhea.ptr + 4),
        .descender = (int16_t)FontBe16(hhea.ptr + 6),
        .line_gap = (int16_t)FontBe16(hhea.ptr + 8),
        .num_glyphs = FontBe16(maxp.ptr + 4),
        .num_h_metrics = FontBe16(hhea.ptr + 34),
        .hmtx = hmtx,
    };
    return out->units_per_em && out->num_h_metrics && hmtx.len / 4 >= out->num_h_metrics;
}

static inline uint16_t
FontHMetricsAdvance(const hmetrics *m, uint16_t gid)
{
    uint16_t at = gid < m->num_h_metrics - 1 ? gid : (uint16_t)(m->num_h_metrics - 1);

    return FontBe16(m->hmtx.ptr + (size_t)at * 4);
}

static bool
FontCbdtParse(const uint8_t *bytes, size_t len, size_t offset, cbdt_font *out)
{
    sfnt_table cblc, cbdt, cmap;
    uint32_t nsizes, best_i = 0, nsub, index_array_off;
    uint8_t best_ppem = 0;
    size_t rec;

    if (!FontSfntFindTable(bytes, len, offset, "CBLC", &cblc) || !FontSfntFindTable(bytes, len, offset, "CBDT", &cbdt) ||
        !FontSfntFindTable(bytes, len, offset, "cmap", &cmap) || cblc.len < 56) {
        return false;
    }
    nsizes = FontBe32(cblc.ptr + 4);
    if (!nsizes) {
        return false;
    }
    for (uint32_t i = 0; i < nsizes; i++) {
        rec = 8 + (size_t)i * 48;
        if (rec + 48 > cblc.len) {
            break;
        }
        if (cblc.ptr[rec + 44] >= best_ppem) {
            best_ppem = cblc.ptr[rec + 44];
            best_i = i;
        }
    }
    rec = 8 + (size_t)best_i * 48;
    index_array_off = FontBe32(cblc.ptr + rec);
    nsub = FontBe32(cblc.ptr + rec + 8);
    if (!best_ppem || !nsub) {
        return false;
    }
    *out = (cbdt_font){
        .cmap = cmap,
        .cblc = cblc,
        .cbdt = cbdt,
        .ppem = best_ppem,
        .strike_start = FontBe16(cblc.ptr + rec + 40),
        .strike_end = FontBe16(cblc.ptr + rec + 42),
        .index_array_off = index_array_off,
        .index_subtables = nsub,
    };
    return true;
}

static inline uint16_t
FontCbdtGlyphIndex(const cbdt_font *f, uint32_t cp)
{
    return FontSfntCmapLookup(f->cmap, cp);
}

static bool
FontCbdtSpan(const cbdt_font *f, uint16_t gid, sfnt_table *out)
{
    sfnt_table cblc = f->cblc;
    uint64_t base = f->index_array_off;

    if (gid < f->strike_start || gid > f->strike_end) {
        return false;
    }
    for (uint32_t j = 0; j < f->index_subtables; j++) {
        uint64_t arr = base + (uint64_t)j * 8, st, o1_at;
        uint16_t first, last;
        uint32_t add, image_off, o1, o2;
        uint64_t start, end;

        if (arr + 8 > cblc.len) {
            return false;
        }
        first = FontBe16(cblc.ptr + arr);
        last = FontBe16(cblc.ptr + arr + 2);
        add = FontBe32(cblc.ptr + arr + 4);
        if (gid < first || gid > last) {
            continue;
        }
        st = base + add;
        if (st + 8 > cblc.len || FontBe16(cblc.ptr + st) != 1 || FontBe16(cblc.ptr + st + 2) != 17) {
            return false;
        }
        image_off = FontBe32(cblc.ptr + st + 4);
        o1_at = st + 8 + (uint64_t)(gid - first) * 4;
        if (o1_at + 8 > cblc.len) {
            return false;
        }
        o1 = FontBe32(cblc.ptr + o1_at);
        o2 = FontBe32(cblc.ptr + o1_at + 4);
        if (o2 <= o1) {
            return false;
        }
        start = (uint64_t)image_off + o1;
        end = (uint64_t)image_off + o2;
        if (end > f->cbdt.len || start >= end) {
            return false;
        }
        *out = (sfnt_table){ f->cbdt.ptr + start, (size_t)(end - start) };
        return true;
    }
    return false;
}

static inline bool
FontCbdtHasBitmap(const cbdt_font *f, uint16_t gid)
{
    sfnt_table span;

    return FontCbdtSpan(f, gid, &span);
}

static int
FontCbdtRasterize(const cbdt_font *f, uint16_t gid, float size_px, glyph_bitmap *out)
{
    sfnt_table span;
    uint32_t data_len;
    bitmap decoded;
    rgba_image scaled;
    float scale, adv_src, advance;
    int rc;

    if (!FontCbdtSpan(f, gid, &span) || span.len < 9) {
        return FONT_GLYPH_NOT_FOUND;
    }
    data_len = FontBe32(span.ptr + 5);
    if (9 + (uint64_t)data_len > span.len || data_len < 8 || memcmp(span.ptr + 9, "\x89PNG", 4)) {
        return FONT_GLYPH_NOT_FOUND;
    }
    if (!GraphicsImageDecode((str){ (const char *)span.ptr + 9, data_len }, &decoded)) {
        return FONT_GLYPH_NOT_FOUND;
    }
    scale = size_px / (float)f->ppem;
    rc = FontSfntScaleRgba(decoded.rgba, decoded.width, decoded.height, scale, &scaled);
    adv_src = span.ptr[4] ? (float)span.ptr[4] : span.ptr[1] ? (float)span.ptr[1] : (float)decoded.width;
    GraphicsBitmapFree(&decoded);
    if (rc) {
        return rc;
    }
    advance = roundf(adv_src * scale);
    *out = (glyph_bitmap){
        .width = scaled.width,
        .height = scaled.height,
        .bearing_x = FontSignedPixel((float)(int8_t)span.ptr[2] * scale),
        .bearing_y = FontSignedPixel((float)(int8_t)span.ptr[3] * scale),
        .advance = advance < 1 ? 1 : advance > 65535 ? 65535 : advance,
        .pixels = scaled.pixels,
        .color = true,
    };
    return FONT_OK;
}

static bool
FontSbixStrike(const sbix_font *f, size_t index, sfnt_table *out)
{
    uint32_t start, other;
    size_t end = f->sbix.len, header_len = 4 + ((size_t)f->metrics.num_glyphs + 1) * 4;

    if (index >= f->num_strikes || !FontSfntReadU32(f->sbix, 8 + index * 4, &start)) {
        return false;
    }
    for (size_t i = 0; i < f->num_strikes; i++) {
        if (i == index) {
            continue;
        }
        if (!FontSfntReadU32(f->sbix, 8 + i * 4, &other) || other == start) {
            return false;
        }
        if (other > start && other < end) {
            end = other;
        }
    }
    if (start < 8 + (size_t)f->num_strikes * 4 || start > end || end > f->sbix.len || end - start < header_len ||
        !FontBe16(f->sbix.ptr + start)) {
        return false;
    }
    *out = (sfnt_table){ f->sbix.ptr + start, end - start };
    return true;
}

static bool
FontSbixParse(const uint8_t *bytes, size_t len, size_t offset, hmetrics metrics, sbix_font *out)
{
    sfnt_table sbix, cmap, strike;
    uint16_t flags;
    uint32_t count;

    if (!FontSfntFindTable(bytes, len, offset, "sbix", &sbix) || !FontSfntFindTable(bytes, len, offset, "cmap", &cmap) ||
        sbix.len < 8 || FontBe16(sbix.ptr) != 1) {
        return false;
    }
    flags = FontBe16(sbix.ptr + 2);
    count = FontBe32(sbix.ptr + 4);
    if (!(flags & 1) || (flags & ~3u) || !count || count > FONT_SBIX_MAX_STRIKES || count > (sbix.len - 8) / 4) {
        return false;
    }
    *out = (sbix_font){ .sbix = sbix, .cmap = cmap, .metrics = metrics, .num_strikes = (uint16_t)count };
    for (size_t i = 0; i < count; i++) {
        if (!FontSbixStrike(out, i, &strike)) {
            return false;
        }
    }
    return true;
}

static inline uint16_t
FontSbixGlyphIndex(const sbix_font *f, uint32_t cp)
{
    uint16_t gid = FontSfntCmapLookup(f->cmap, cp);

    return gid < f->metrics.num_glyphs ? gid : 0;
}

static bool
FontSbixImage(const sbix_font *f, sfnt_table data, uint16_t gid, sbix_image *out)
{
    size_t header = 4 + ((size_t)f->metrics.num_glyphs + 1) * 4;
    uint16_t current = gid;
    bool have_origin = false;

    for (int d = 0; d < FONT_SBIX_MAX_DUPES; d++) {
        uint32_t start, end, width, height;
        const uint8_t *rec;
        sfnt_table png;

        if (current >= f->metrics.num_glyphs || !FontSfntReadU32(data, 4 + (size_t)current * 4, &start) ||
            !FontSfntReadU32(data, 8 + (size_t)current * 4, &end) || start < header || start > end || end > data.len ||
            end - start < 8) {
            return false;
        }
        rec = data.ptr + start;
        if (!have_origin) {
            out->x = (int16_t)FontBe16(rec);
            out->y = (int16_t)FontBe16(rec + 2);
            have_origin = true;
        }
        if (!memcmp(rec + 4, "dupe", 4)) {
            if (end - start != 10) {
                return false;
            }
            current = FontBe16(rec + 8);
            continue;
        }
        if (memcmp(rec + 4, "png ", 4)) {
            return false;
        }
        png = (sfnt_table){ rec + 8, end - start - 8 };
        if (png.len < 24 || png.len > FONT_SBIX_MAX_IMAGE || memcmp(png.ptr, "\x89PNG\r\n\x1a\n", 8) ||
            memcmp(png.ptr + 12, "IHDR", 4)) {
            return false;
        }
        width = FontBe32(png.ptr + 16);
        height = FontBe32(png.ptr + 20);
        if (!width || !height || width > IMAGE_MAX_DIMENSION || height > IMAGE_MAX_DIMENSION) {
            return false;
        }
        out->png = png;
        out->ppem = FontBe16(data.ptr);
        return true;
    }
    return false;
}

static bool
FontSbixHasBitmap(const sbix_font *f, uint16_t gid)
{
    for (size_t i = 0; i < f->num_strikes; i++) {
        sfnt_table strike;
        sbix_image img;

        if (FontSbixStrike(f, i, &strike) && FontSbixImage(f, strike, gid, &img)) {
            return true;
        }
    }
    return false;
}

static bool
FontSbixBetter(uint16_t candidate, uint16_t current, float size)
{
    bool candidate_large = (float)candidate >= size, current_large = (float)current >= size;

    if (candidate_large != current_large) {
        return candidate_large;
    }
    return candidate_large ? candidate < current : candidate > current;
}

static int
FontSbixRasterize(const sbix_font *f, uint16_t gid, float size_px, glyph_bitmap *out)
{
    sbix_image selected, img;
    bool have = false;
    bitmap decoded;
    rgba_image scaled;
    float scale, em_scale, advance;
    int rc;

    if (!isfinite(size_px) || size_px <= 0) {
        return FONT_INVALID;
    }
    for (size_t i = 0; i < f->num_strikes; i++) {
        sfnt_table strike;

        if (!FontSbixStrike(f, i, &strike) || !FontSbixImage(f, strike, gid, &img)) {
            continue;
        }
        if (!have || FontSbixBetter(img.ppem, selected.ppem, size_px)) {
            selected = img;
            have = true;
        }
    }
    if (!have || !GraphicsImageDecode((str){ (const char *)selected.png.ptr, selected.png.len }, &decoded)) {
        return FONT_GLYPH_NOT_FOUND;
    }
    scale = size_px / (float)selected.ppem;
    rc = FontSfntScaleRgba(decoded.rgba, decoded.width, decoded.height, scale, &scaled);
    if (rc) {
        GraphicsBitmapFree(&decoded);
        return rc;
    }
    em_scale = size_px / (float)f->metrics.units_per_em;
    advance = roundf((float)FontHMetricsAdvance(&f->metrics, gid) * em_scale);
    *out = (glyph_bitmap){
        .width = scaled.width,
        .height = scaled.height,
        .bearing_x = FontSignedPixel((float)selected.x * scale),
        .bearing_y = FontSignedPixel(((float)selected.y + (float)decoded.height) * scale),
        .advance = advance > 65535 ? 65535 : advance,
        .pixels = scaled.pixels,
        .color = true,
    };
    GraphicsBitmapFree(&decoded);
    return FONT_OK;
}

static bool
FontColrParse(const uint8_t *bytes, size_t len, size_t offset, colr_font *out)
{
    sfnt_table colr, cpal;
    uint16_t num_base, num_layers, num_entries, num_palettes, num_colors, first;
    uint32_t base_off, layer_off, colors_off;

    if (!FontSfntFindTable(bytes, len, offset, "COLR", &colr) || !FontSfntFindTable(bytes, len, offset, "CPAL", &cpal) ||
        !FontSfntReadU16(colr, 2, &num_base) || !FontSfntReadU32(colr, 4, &base_off) ||
        !FontSfntReadU32(colr, 8, &layer_off) || !FontSfntReadU16(colr, 12, &num_layers) || !num_base || !num_layers ||
        base_off > colr.len || colr.len - base_off < (size_t)num_base * 6 || layer_off > colr.len ||
        colr.len - layer_off < (size_t)num_layers * 4) {
        return false;
    }
    if (!FontSfntReadU16(cpal, 2, &num_entries) || !FontSfntReadU16(cpal, 4, &num_palettes) ||
        !FontSfntReadU16(cpal, 6, &num_colors) || !FontSfntReadU32(cpal, 8, &colors_off) ||
        !FontSfntReadU16(cpal, 12, &first) || !num_palettes || !num_entries ||
        (size_t)first + num_entries > num_colors || colors_off > cpal.len ||
        cpal.len - colors_off < (size_t)num_colors * 4) {
        return false;
    }
    *out = (colr_font){
        .base_records = { colr.ptr + base_off, (size_t)num_base * 6 },
        .layer_records = { colr.ptr + layer_off, (size_t)num_layers * 4 },
        .palette = { cpal.ptr + colors_off + (size_t)first * 4, (size_t)num_entries * 4 },
    };
    return true;
}

static bool
FontColrLayers(const colr_font *f, uint16_t gid, colr_layers *out)
{
    size_t lo = 0, hi = f->base_records.len / 6;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const uint8_t *rec = f->base_records.ptr + mid * 6;
        uint16_t g = FontBe16(rec);

        if (gid < g) {
            hi = mid;
        } else if (gid > g) {
            lo = mid + 1;
        } else {
            size_t first = FontBe16(rec + 2), n = FontBe16(rec + 4);

            if (!n || first + n > f->layer_records.len / 4) {
                return false;
            }
            *out = (colr_layers){ { f->layer_records.ptr + first * 4, n * 4 }, f->palette };
            return true;
        }
    }
    return false;
}

static inline size_t
FontColrLayerCount(const colr_layers *l)
{
    return l->records.len / 4;
}

static inline void
FontColrLayer(const colr_layers *l, size_t i, uint16_t *glyph_id, uint16_t *palette_index)
{
    *glyph_id = FontBe16(l->records.ptr + i * 4);
    *palette_index = FontBe16(l->records.ptr + i * 4 + 2);
}

static void
FontColrColor(const colr_layers *l, uint16_t palette_index, const uint8_t fg[4], uint8_t out[4])
{
    size_t at = (size_t)palette_index * 4;

    if (palette_index == FONT_COLR_FOREGROUND) {
        memcpy(out, fg, 4);
    } else if (at + 4 > l->palette.len) {
        memset(out, 0, 4);
    } else {
        out[0] = l->palette.ptr[at + 2];
        out[1] = l->palette.ptr[at + 1];
        out[2] = l->palette.ptr[at];
        out[3] = l->palette.ptr[at + 3];
    }
}

static void
FontColrComposite(uint8_t *dst, size_t dw, const uint8_t *cover, size_t w, size_t h, size_t x, size_t y, const uint8_t rgba[4])
{
    for (size_t row = 0; row < h; row++) {
        for (size_t col = 0; col < w; col++) {
            uint32_t sa = (uint32_t)cover[row * w + col] * rgba[3] / 255, da, out_a;
            uint8_t *d;

            if (!sa) {
                continue;
            }
            d = dst + ((y + row) * dw + x + col) * 4;
            da = d[3];
            out_a = sa + da * (255 - sa) / 255;
            if (!out_a) {
                continue;
            }
            for (int ch = 0; ch < 3; ch++) {
                uint32_t v = ((uint32_t)rgba[ch] * sa + (uint32_t)d[ch] * da * (255 - sa) / 255) / out_a;

                d[ch] = (uint8_t)(v > 255 ? 255 : v);
            }
            d[3] = (uint8_t)out_a;
        }
    }
}

static bool
FontCollectionOffset(const uint8_t *bytes, size_t len, uint32_t index, size_t *out)
{
    size_t offset = 0;
    uint16_t tables;

    if (len < 12) {
        return false;
    }
    if (!memcmp(bytes, "ttcf", 4)) {
        uint32_t version = FontBe32(bytes + 4), count = FontBe32(bytes + 8);

        if ((version != 0x00010000 && version != 0x00020000) || index >= count || count > (len - 12) / 4) {
            return false;
        }
        offset = FontBe32(bytes + 12 + (size_t)index * 4);
        if (offset > len - 12) {
            return false;
        }
    } else if (index) {
        return false;
    }
    switch (FontBe32(bytes + offset)) {
    case 0x00010000: case 0x31000000: case 0x74797031: case 0x4f54544f: case 0x74727565: break;
    default: return false;
    }
    tables = FontBe16(bytes + offset + 4);
    if (tables > (len - offset - 12) / 16) {
        return false;
    }
    for (size_t t = 0; t < tables; t++) {
        const uint8_t *entry = bytes + offset + 12 + t * 16;
        uint32_t start = FontBe32(entry + 8), n = FontBe32(entry + 12);

        if (start > len || n > len - start) {
            return false;
        }
    }
    *out = offset;
    return true;
}

static int
FontOpen(font *f, const uint8_t *bytes, size_t len, uint32_t index)
{
    size_t offset;

    memset(f, 0, sizeof *f);
    if (!bytes || !FontCollectionOffset(bytes, len, index, &offset) || len > INT_MAX) {
        return FONT_INVALID;
    }
    f->bytes = bytes;
    f->len = len;
    f->index = index;
    if (!FontHMetricsParse(bytes, len, offset, &f->hmetrics)) {
        return FONT_INVALID;
    }
    f->outline = offset <= len - 12 && stbtt_InitFont(&f->info, bytes, (int)offset) != 0;
    f->has_cbdt = FontCbdtParse(bytes, len, offset, &f->cbdt);
    f->has_sbix = FontSbixParse(bytes, len, offset, f->hmetrics, &f->sbix);
    f->has_colr = f->outline && FontColrParse(bytes, len, offset, &f->colr);
    if (!f->outline && !f->has_cbdt && !f->has_sbix) {
        return FONT_INVALID;
    }
    return FONT_OK;
}

static inline float
FontUnitPixels(const font *f, float size_px)
{
    return size_px / (float)f->hmetrics.units_per_em;
}

static font_metrics
FontMetrics(const font *f, float size_px)
{
    float scale = FontUnitPixels(f, size_px);

    return (font_metrics){
        .ascender = (float)f->hmetrics.ascender * scale,
        .descender = (float)f->hmetrics.descender * scale,
        .line_gap = (float)f->hmetrics.line_gap * scale,
        .units_per_em = f->hmetrics.units_per_em,
    };
}

static inline int
FontAdvanceWidth(const font *f, uint16_t gid, uint16_t *out)
{
    if (gid >= f->hmetrics.num_glyphs) {
        return FONT_GLYPH_NOT_FOUND;
    }
    *out = FontHMetricsAdvance(&f->hmetrics, gid);
    return FONT_OK;
}

static uint16_t
FontGlyphIndex(const font *f, uint32_t cp)
{
    uint16_t g;
    int og;

    if (f->has_sbix && (g = FontSbixGlyphIndex(&f->sbix, cp))) {
        return g;
    }
    if (f->has_cbdt && (g = FontCbdtGlyphIndex(&f->cbdt, cp))) {
        return g;
    }
    if (!f->outline) {
        return 0;
    }
    og = stbtt_FindGlyphIndex(&f->info, (int)cp);
    return og > 0 && og <= UINT16_MAX ? (uint16_t)og : 0;
}

static bool
FontHasDrawable(const font *f, uint16_t gid)
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    if (f->has_sbix && FontSbixHasBitmap(&f->sbix, gid)) {
        return true;
    }
    if (f->has_cbdt && FontCbdtHasBitmap(&f->cbdt, gid)) {
        return true;
    }
    return f->outline && stbtt_GetGlyphBox(&f->info, gid, &x0, &y0, &x1, &y1) && x0 < x1 && y0 < y1;
}

static int
FontGlyphBox(const font *f, uint16_t gid, float scale, font_box *out)
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    stbtt_GetGlyphBitmapBox(&f->info, gid, scale, scale, &x0, &y0, &x1, &y1);
    if (x1 <= x0 || y1 <= y0) {
        return FONT_GLYPH_NOT_FOUND;
    }
    if (x1 - x0 > UINT16_MAX || y1 - y0 > UINT16_MAX) {
        return FONT_INVALID;
    }
    *out = (font_box){ x0, y0, (uint16_t)(x1 - x0), (uint16_t)(y1 - y0) };
    return FONT_OK;
}

static int
FontRasterizeLayers(const font *f, const colr_layers *layers, float size_px, float advance, glyph_bitmap *out)
{
    static const uint8_t neutral[4] = { 0xC0, 0xC0, 0xC0, 0xFF };
    float scale = stbtt_ScaleForMappingEmToPixels(&f->info, size_px);
    int32_t ux0 = INT32_MAX, uy0 = INT32_MAX, ux1 = INT32_MIN, uy1 = INT32_MIN;
    size_t n = FontColrLayerCount(layers), cover_cap = 0;
    uint8_t *pixels, *cover = NULL;
    uint16_t w, h;

    for (size_t i = 0; i < n; i++) {
        uint16_t g, pal;
        font_box b;

        FontColrLayer(layers, i, &g, &pal);
        if (FontGlyphBox(f, g, scale, &b)) {
            continue;
        }
        ux0 = b.x0 < ux0 ? b.x0 : ux0;
        uy0 = b.y0 < uy0 ? b.y0 : uy0;
        ux1 = b.x0 + b.w > ux1 ? b.x0 + b.w : ux1;
        uy1 = b.y0 + b.h > uy1 ? b.y0 + b.h : uy1;
    }
    if (ux1 <= ux0 || uy1 <= uy0) {
        return FONT_GLYPH_NOT_FOUND;
    }
    if ((int64_t)ux1 - ux0 > UINT16_MAX || (int64_t)uy1 - uy0 > UINT16_MAX) {
        return FONT_INVALID;
    }
    w = (uint16_t)(ux1 - ux0);
    h = (uint16_t)(uy1 - uy0);
    pixels = calloc((size_t)w * h, 4);
    if (!pixels) {
        return FONT_OUT_OF_MEMORY;
    }
    for (size_t i = 0; i < n; i++) {
        uint16_t g, pal;
        uint8_t rgba[4];
        font_box b;

        FontColrLayer(layers, i, &g, &pal);
        if (FontGlyphBox(f, g, scale, &b)) {
            continue;
        }
        FontColrColor(layers, pal, neutral, rgba);
        if (!rgba[3]) {
            continue;
        }
        if ((size_t)b.w * b.h > cover_cap) {
            uint8_t *grown = realloc(cover, (size_t)b.w * b.h);

            if (!grown) {
                free(cover);
                free(pixels);
                return FONT_OUT_OF_MEMORY;
            }
            cover = grown;
            cover_cap = (size_t)b.w * b.h;
        }
        stbtt_MakeGlyphBitmap(&f->info, cover, b.w, b.h, b.w, scale, scale, g);
        FontColrComposite(pixels, w, cover, b.w, b.h, (size_t)(b.x0 - ux0), (size_t)(b.y0 - uy0), rgba);
    }
    free(cover);
    *out = (glyph_bitmap){
        .width = w,
        .height = h,
        .bearing_x = FontClampI16(ux0),
        .bearing_y = FontClampI16(-(int64_t)uy0),
        .advance = advance,
        .pixels = pixels,
        .color = true,
    };
    return FONT_OK;
}

static int
FontRasterizeInto(const font *f, uint16_t gid, float size_px, uint8_t *dst, size_t stride, uint16_t max_w, uint16_t max_h,
                  glyph_bitmap *out)
{
    uint16_t adv;
    float advance, scale;
    font_box box;
    colr_layers layers;
    int rc;

    if (f->has_sbix && (rc = FontSbixRasterize(&f->sbix, gid, size_px, out)) != FONT_GLYPH_NOT_FOUND) {
        if (!rc && f->outline) {
            int x = 0, y = 0, x1 = 0, y1 = 0;
            float unit = FontUnitPixels(f, size_px);

            if (stbtt_IsGlyphEmpty(&f->info, gid) || !stbtt_GetGlyphBox(&f->info, gid, &x, &y, &x1, &y1)) {
                x = y = 0;
            }
            out->bearing_x = FontClampI16((int64_t)out->bearing_x + FontSignedPixel((float)x * unit));
            out->bearing_y = FontClampI16((int64_t)out->bearing_y + FontSignedPixel((float)y * unit));
        }
        return rc;
    }
    if (f->has_cbdt && (rc = FontCbdtRasterize(&f->cbdt, gid, size_px, out)) != FONT_GLYPH_NOT_FOUND) {
        return rc;
    }
    if ((rc = FontAdvanceWidth(f, gid, &adv))) {
        return rc;
    }
    advance = (float)adv * FontUnitPixels(f, size_px);
    *out = (glyph_bitmap){ .advance = advance };
    if (!f->outline) {
        return FONT_OK;
    }
    if (f->has_colr && FontColrLayers(&f->colr, gid, &layers) &&
        (rc = FontRasterizeLayers(f, &layers, size_px, advance, out)) != FONT_GLYPH_NOT_FOUND) {
        return rc;
    }
    scale = stbtt_ScaleForMappingEmToPixels(&f->info, size_px);
    if ((rc = FontGlyphBox(f, gid, scale, &box))) {
        return rc == FONT_GLYPH_NOT_FOUND ? FONT_OK : rc;
    }
    out->bearing_x = FontClampI16(box.x0);
    out->bearing_y = FontClampI16(-(int64_t)box.y0);
    if (dst) {
        out->width = box.w < max_w ? box.w : max_w;
        out->height = box.h < max_h ? box.h : max_h;
        stbtt_MakeGlyphBitmap(&f->info, dst, out->width, out->height, (int)stride, scale, scale, gid);
        return FONT_OK;
    }
    out->pixels = malloc((size_t)box.w * box.h);
    if (!out->pixels) {
        return FONT_OUT_OF_MEMORY;
    }
    out->width = box.w;
    out->height = box.h;
    stbtt_MakeGlyphBitmap(&f->info, out->pixels, box.w, box.h, box.w, scale, scale, gid);
    return FONT_OK;
}

static int
FontRasterize(const font *f, uint16_t gid, float size_px, glyph_bitmap *out)
{
    return FontRasterizeInto(f, gid, size_px, NULL, 0, 0, 0, out);
}

static bool
FontIsColorGlyph(const font *f, uint16_t gid)
{
    colr_layers layers;

    return (f->has_sbix && FontSbixHasBitmap(&f->sbix, gid)) || (f->has_cbdt && FontCbdtHasBitmap(&f->cbdt, gid)) ||
           (f->outline && f->has_colr && FontColrLayers(&f->colr, gid, &layers));
}

static type_options
FontTypeDefaultOptions(void)
{
    return (type_options){ .atlas_width = 1024, .atlas_height = 1024, .cache_capacity = 2048 };
}

static void
FontTypeClearMemo(type_context *t)
{
    for (size_t i = 0; i < TYPE_MEMO_N; i++) {
        t->resolve_memo[i].key = UINT32_MAX;
    }
}

static void
FontTypeResetGlyphCaches(type_context *t)
{
    GlyphCacheReset(&t->cache, t->cache.capacity);
    GlyphCacheReset(&t->color_cache, t->color_cache.capacity);
    memset(t->fixed_set, 0, sizeof t->fixed_set);
}

static int
FontTypeInit(type_context *t, type_options options)
{
    memset(t, 0, sizeof *t);
    if (!options.atlas_width || !options.atlas_height || !options.cache_capacity) {
        return FONT_INVALID;
    }
    t->options = options;
    t->bold = t->italic = t->bold_italic = -1;
    GlyphAtlasInit(&t->atlas, 1);
    GlyphAtlasInit(&t->color_atlas, 4);
    t->cache_glyphs = malloc(((size_t)options.cache_capacity + 1) * sizeof *t->cache_glyphs);
    t->color_glyphs = malloc(((size_t)options.cache_capacity + 1) * sizeof *t->color_glyphs);
    if (!t->cache_glyphs || !t->color_glyphs || GlyphCacheInit(&t->cache, options.cache_capacity) ||
        GlyphCacheInit(&t->color_cache, options.cache_capacity)) {
        FontTypeFree(t);
        return FONT_OUT_OF_MEMORY;
    }
    GlyphCacheReset(&t->cache, 0);
    GlyphCacheReset(&t->color_cache, 0);
    FontTypeClearMemo(t);
    return FONT_OK;
}

static void
FontTypeReleaseLoaded(loaded_font *l)
{
    if (l->release) {
        l->release(l->bytes, l->len);
    } else {
        free(l->bytes);
    }
}

static void
FontTypeFreeFonts(type_context *t)
{
    for (size_t i = 0; i < t->lazy_len; i++) {
        free(t->lazy_fonts[i].name);
    }
    for (size_t i = 0; i < t->owned_len; i++) {
        FontTypeReleaseLoaded(&t->owned_fonts[i]);
    }
    t->lazy_len = 0;
    t->owned_len = 0;
}

static void
FontTypeFree(type_context *t)
{
    FontTypeFreeFonts(t);
    free(t->faces);
    free(t->lazy_fonts);
    free(t->owned_fonts);
    free(t->cache_glyphs);
    free(t->color_glyphs);
    GlyphCacheFree(&t->cache);
    GlyphCacheFree(&t->color_cache);
    GlyphAtlasFree(&t->atlas);
    GlyphAtlasFree(&t->color_atlas);
    memset(t, 0, sizeof *t);
}

static void
FontTypeClearFonts(type_context *t)
{
    t->faces_len = 0;
    FontTypeFreeFonts(t);
    t->has_primary = false;
    FontTypeClearMemo(t);
    t->bold = t->italic = t->bold_italic = -1;
    FontTypeResetGlyphCaches(t);
    t->ascii_size = 0;
}

static int32_t *
FontTypeStyleSlot(type_context *t, font_style style)
{
    if ((style & FONT_STYLE_BOLD) && (style & FONT_STYLE_ITALIC)) {
        return &t->bold_italic;
    }
    if (style & FONT_STYLE_BOLD) {
        return &t->bold;
    }
    if (style & FONT_STYLE_ITALIC) {
        return &t->italic;
    }
    return NULL;
}

static void
FontTypeSelectStyleFace(type_context *t, font_id id, font_style style)
{
    int32_t *slot = FontTypeStyleSlot(t, style);

    if (slot) {
        *slot = (int32_t)id;
    }
}

static int
FontTypeAddFont(type_context *t, const uint8_t *bytes, size_t len, face_options options, font_id *out)
{
    face f = { .id = (font_id)t->faces_len, .style = options.style };
    int rc = FontOpen(&f.font, bytes, len, options.index);

    if (rc) {
        return rc;
    }
    if (t->faces_len == t->faces_cap) {
        size_t cap = t->faces_cap ? t->faces_cap * 2 : 8;
        face *p = realloc(t->faces, cap * sizeof *p);

        if (!p) {
            return FONT_OUT_OF_MEMORY;
        }
        t->faces = p;
        t->faces_cap = cap;
    }
    t->faces[t->faces_len++] = f;
    if (!t->has_primary) {
        t->has_primary = true;
        t->primary = f.id;
    }
    FontTypeClearMemo(t);
    FontTypeSelectStyleFace(t, f.id, options.style);
    if (out) {
        *out = f.id;
    }
    return FONT_OK;
}

static int
FontTypeAddOwnedFont(type_context *t, loaded_font loaded, face_options options, font_id *out)
{
    int rc;

    if (t->owned_len == t->owned_cap) {
        size_t cap = t->owned_cap ? t->owned_cap * 2 : 8;
        loaded_font *p = realloc(t->owned_fonts, cap * sizeof *p);

        if (!p) {
            FontTypeReleaseLoaded(&loaded);
            return FONT_OUT_OF_MEMORY;
        }
        t->owned_fonts = p;
        t->owned_cap = cap;
    }
    options.index = loaded.index;
    rc = FontTypeAddFont(t, loaded.bytes, loaded.len, options, out);
    if (rc) {
        FontTypeReleaseLoaded(&loaded);
        return rc;
    }
    t->owned_fonts[t->owned_len++] = loaded;
    return FONT_OK;
}

static int
FontTypeAddLazyFont(type_context *t, str name, face_options options, bool exact, font_loader loader)
{
    lazy_font lf = { .options = options, .exact = exact, .loader = loader };

    for (size_t i = 0; i < t->lazy_len; i++) {
        const lazy_font *l = &t->lazy_fonts[i];

        if (StrEqNoCase((str){ l->name, l->name_len }, name) && l->options.style == options.style && l->exact == exact) {
            return FONT_OK;
        }
    }
    if (t->lazy_len == t->lazy_cap) {
        size_t cap = t->lazy_cap ? t->lazy_cap * 2 : 16;
        lazy_font *p = realloc(t->lazy_fonts, cap * sizeof *p);

        if (!p) {
            return FONT_OUT_OF_MEMORY;
        }
        t->lazy_fonts = p;
        t->lazy_cap = cap;
    }
    lf.name = StrDup(name);
    if (!lf.name) {
        return FONT_OUT_OF_MEMORY;
    }
    lf.name_len = name.len;
    t->lazy_fonts[t->lazy_len++] = lf;
    FontTypeClearMemo(t);
    return FONT_OK;
}

static int
FontTypeLoadLazy(type_context *t, size_t index, bool *found, font_id *out)
{
    lazy_font *c = &t->lazy_fonts[index];
    loaded_font loaded = { 0 };
    face_options options = c->options;
    int rc;

    *found = false;
    if (c->attempted) {
        *found = c->has_id;
        *out = c->id;
        return FONT_OK;
    }
    rc = c->loader((str){ c->name, c->name_len }, options.style, c->exact, &loaded);
    if (rc == FONT_OUT_OF_MEMORY) {
        return rc;
    }
    c->attempted = true;
    if (rc) {
        return FONT_OK;
    }
    for (size_t i = 0; i < t->faces_len; i++) {
        const font *f = &t->faces[i].font;

        if (f->index == loaded.index && f->len == loaded.len && (f->bytes == loaded.bytes || !memcmp(f->bytes, loaded.bytes, loaded.len))) {
            FontTypeReleaseLoaded(&loaded);
            FontTypeSelectStyleFace(t, t->faces[i].id, options.style);
            c->has_id = true;
            c->id = t->faces[i].id;
            *found = true;
            *out = c->id;
            return FONT_OK;
        }
    }
    rc = FontTypeAddOwnedFont(t, loaded, options, out);
    if (rc == FONT_OUT_OF_MEMORY) {
        c->attempted = false;
        return rc;
    }
    if (rc) {
        return FONT_OK;
    }
    c = &t->lazy_fonts[index];
    c->has_id = true;
    c->id = *out;
    *found = true;
    return FONT_OK;
}

static size_t
FontTypeStyleFallbacks(font_style style, font_style out[3])
{
    if ((style & FONT_STYLE_BOLD) && (style & FONT_STYLE_ITALIC)) {
        out[0] = FONT_STYLE_BOLD | FONT_STYLE_ITALIC;
        out[1] = FONT_STYLE_ITALIC;
        out[2] = FONT_STYLE_BOLD;
        return 3;
    }
    if (style & (FONT_STYLE_BOLD | FONT_STYLE_ITALIC)) {
        out[0] = style & (FONT_STYLE_BOLD | FONT_STYLE_ITALIC);
        return 1;
    }
    return 0;
}

static int
FontTypeLoadStyle(type_context *t, font_style style)
{
    font_style wants[3];
    size_t n = FontTypeStyleFallbacks(style, wants);

    for (size_t k = 0; k < n; k++) {
        int32_t *slot = FontTypeStyleSlot(t, wants[k]);

        if (*slot >= 0) {
            return FONT_OK;
        }
        for (size_t i = 0; i < t->lazy_len; i++) {
            bool found;
            font_id id;
            int rc;

            if (t->lazy_fonts[i].options.style == wants[k] && (rc = FontTypeLoadLazy(t, i, &found, &id))) {
                return rc;
            }
        }
        if (*slot >= 0) {
            return FONT_OK;
        }
    }
    return FONT_OK;
}

static bool
FontTypeStyleFace(type_context *t, font_style style, font_id *out)
{
    font_style wants[3];
    size_t n = FontTypeStyleFallbacks(style, wants);

    for (size_t k = 0; k < n; k++) {
        int32_t slot = *FontTypeStyleSlot(t, wants[k]);

        if (slot >= 0) {
            *out = (font_id)slot;
            return true;
        }
    }
    return false;
}

static uint16_t
FontTypeDrawableGlyph(const type_context *t, font_id id, uint32_t cp)
{
    const font *f = &t->faces[id].font;
    uint16_t g = FontGlyphIndex(f, cp);
    bool space = cp == 0x20 || cp == 0xA0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x205F || cp == 0x3000;

    return g && (space || FontHasDrawable(f, g)) ? g : 0;
}

static int
FontTypeResolve(type_context *t, uint32_t cp, font_style style, font_id *id, uint16_t *gid)
{
    font_id styled;
    int rc;

    if (!t->has_primary) {
        return FONT_INVALID;
    }
    if ((rc = FontTypeLoadStyle(t, style))) {
        return rc;
    }
    if (FontTypeStyleFace(t, style, &styled) && (*gid = FontTypeDrawableGlyph(t, styled, cp))) {
        *id = styled;
        return FONT_OK;
    }
    if ((*gid = FontTypeDrawableGlyph(t, t->primary, cp))) {
        *id = t->primary;
        return FONT_OK;
    }
    for (size_t i = 0; i < t->lazy_len; i++) {
        const lazy_font *l = &t->lazy_fonts[i];
        bool found;
        font_id lid;

        if (l->options.style || (l->options.emoji_only && !UnicodeEastAsianIsEmoji(cp))) {
            continue;
        }
        if ((rc = FontTypeLoadLazy(t, i, &found, &lid))) {
            return rc;
        }
        if (found && (*gid = FontTypeDrawableGlyph(t, lid, cp))) {
            *id = lid;
            return FONT_OK;
        }
    }
    *id = t->primary;
    *gid = 0;
    return FONT_OK;
}

static inline uint32_t
FontTypeStyleFlags(font_style style)
{
    return style & (FONT_STYLE_BOLD | FONT_STYLE_ITALIC);
}

static int
FontTypeResolveMemo(type_context *t, uint32_t cp, font_style style, font_id *id, uint16_t *gid)
{
    uint32_t key = cp | FontTypeStyleFlags(style) << 21;
    type_memo *e = &t->resolve_memo[(key * 0x9E3779B1u) >> 20];
    int rc;

    if (e->key == key) {
        *id = e->id;
        *gid = e->gid;
        return FONT_OK;
    }
    if ((rc = FontTypeResolve(t, cp, style, id, gid))) {
        return rc;
    }
    *e = (type_memo){ key, *id, *gid };
    return FONT_OK;
}

static inline uint64_t
FontTypeCacheKey(font_id id, uint16_t gid, uint16_t size_u, font_style style)
{
    return (uint64_t)id << 34 | (uint64_t)gid << 18 | (uint64_t)size_u << 2 | FontTypeStyleFlags(style);
}

static int
FontTypeLayout(type_context *t, uint16_t size_u)
{
    const font *primary = &t->faces[t->primary].font;
    font_metrics m = FontMetrics(primary, size_u);
    uint16_t gid = FontGlyphIndex(primary, 'M'), adv;
    float cell_w = ceilf((float)size_u * 0.6f), line = ceilf(m.ascender - m.descender + m.line_gap);
    uint32_t margin = (size_u + 1u) / 2, tile_w, tile_h, area, fit, mono, color;
    uint64_t budget = (uint64_t)t->options.atlas_width * t->options.atlas_height;

    if (gid && !FontAdvanceWidth(primary, gid, &adv)) {
        cell_w = ceilf((float)adv * FontUnitPixels(primary, size_u));
    }
    tile_w = 2 * (uint32_t)(cell_w < 1 ? 1 : cell_w) + margin;
    tile_h = (uint32_t)(line < 1 ? 1 : line) + margin;
    area = tile_w * tile_h;
    fit = budget / area > TYPE_FIXED_N ? (uint32_t)(budget / area - TYPE_FIXED_N) : 0;
    mono = fit < TYPE_MIN_MONO_TILES ? TYPE_MIN_MONO_TILES : fit;
    mono = mono < t->options.cache_capacity ? mono : t->options.cache_capacity;
    color = fit < TYPE_MIN_COLOR_TILES ? TYPE_MIN_COLOR_TILES : fit;
    color = color < t->options.cache_capacity ? color : t->options.cache_capacity;
    if (!GlyphAtlasLayout(&t->atlas, tile_w, tile_h, TYPE_FIXED_N + mono)) {
        return FONT_OUT_OF_MEMORY;
    }
    t->color_atlas.tile_count = 0;
    GlyphCacheReset(&t->cache, mono);
    GlyphCacheReset(&t->color_cache, color);
    return FONT_OK;
}

static bool
FontTypeColorReady(type_context *t)
{
    glyph_atlas *c = &t->color_atlas;

    if (c->tile_count && c->tile_w == t->atlas.tile_w && c->tile_h == t->atlas.tile_h) {
        return true;
    }
    return GlyphAtlasLayout(c, t->atlas.tile_w, t->atlas.tile_h, TYPE_FIXED_N + t->color_cache.capacity);
}

static glyph
FontTypeGlyphOf(font_id id, uint16_t gid, const glyph_bitmap *b, const glyph_atlas *a, uint32_t tile)
{
    glyph g = {
        .font_id = id,
        .glyph_id = gid,
        .advance = b->advance,
        .bearing_x = (float)b->bearing_x,
        .bearing_y = (float)b->bearing_y,
        .color = b->color,
    };
    uint32_t x, y;

    if (b->width && b->height) {
        GlyphAtlasTile(a, tile, &x, &y);
        g.width = (uint16_t)(b->width < a->tile_w ? b->width : a->tile_w);
        g.height = (uint16_t)(b->height < a->tile_h ? b->height : a->tile_h);
        g.atlas_x = (uint16_t)x;
        g.atlas_y = (uint16_t)y;
    }
    return g;
}

static int
FontTypeRasterizeAt(type_context *t, font_id id, uint16_t gid, uint16_t size_u, font_style style, int fixed, glyph *out)
{
    const font *f = &t->faces[id].font;
    uint64_t key = FontTypeCacheKey(id, gid, size_u, style);
    glyph_bitmap b;
    uint32_t slot, tile;
    int rc;

    t->stats.misses++;
    if (!FontIsColorGlyph(f, gid)) {
        slot = fixed >= 0 ? 0 : GlyphCacheInsert(&t->cache, key);
        tile = fixed >= 0 ? (uint32_t)fixed : TYPE_FIXED_N + slot - 1;
        rc = FontRasterizeInto(f, gid, size_u, GlyphAtlasTilePixels(&t->atlas, tile), t->atlas.width,
                               (uint16_t)t->atlas.tile_w, (uint16_t)t->atlas.tile_h, &b);
        if (rc) {
            return rc;
        }
        if (b.pixels) {
            GlyphAtlasStore(&t->atlas, tile, b.pixels, b.width, b.width < t->atlas.tile_w ? b.width : t->atlas.tile_w,
                            b.height < t->atlas.tile_h ? b.height : t->atlas.tile_h);
            free(b.pixels);
        }
        *out = FontTypeGlyphOf(id, gid, &b, &t->atlas, tile);
        if (fixed < 0) {
            t->cache_glyphs[slot] = *out;
        }
        return FONT_OK;
    }
    if ((rc = FontRasterize(f, gid, size_u, &b))) {
        return rc;
    }
    if (b.color && !FontTypeColorReady(t)) {
        free(b.pixels);
        return FONT_OUT_OF_MEMORY;
    }
    {
        glyph_cache *cache = b.color ? &t->color_cache : &t->cache;
        glyph_atlas *atlas = b.color ? &t->color_atlas : &t->atlas;

        slot = fixed >= 0 ? 0 : GlyphCacheInsert(cache, key);
        tile = fixed >= 0 ? (uint32_t)fixed : TYPE_FIXED_N + slot - 1;
        if (b.pixels) {
            GlyphAtlasStore(atlas, tile, b.pixels, b.width, b.width < atlas->tile_w ? b.width : atlas->tile_w,
                            b.height < atlas->tile_h ? b.height : atlas->tile_h);
            free(b.pixels);
        }
        *out = FontTypeGlyphOf(id, gid, &b, atlas, tile);
        if (fixed < 0) {
            (b.color ? t->color_glyphs : t->cache_glyphs)[slot] = *out;
        }
    }
    return FONT_OK;
}

static int
FontTypeFixedSlot(uint32_t cp, font_style style)
{
    if (style & (FONT_STYLE_BOLD | FONT_STYLE_ITALIC)) {
        return -1;
    }
    if (cp >= TYPE_ASCII_LO && cp <= TYPE_ASCII_HI) {
        return (int)(cp - TYPE_ASCII_LO);
    }
    return cp == 0xFFFD ? TYPE_ASCII_N : -1;
}

static int
FontTypeRasterizeFixed(type_context *t, uint32_t cp, int slot)
{
    font_id id;
    uint16_t gid;
    int rc = FontTypeResolve(t, cp, 0, &id, &gid);

    if (!rc && !(rc = FontTypeRasterizeAt(t, id, gid, t->ascii_size, 0, slot, &t->fixed[slot]))) {
        t->fixed_set[slot] = true;
    }
    return rc;
}

static int
FontTypeWarmAscii(type_context *t)
{
    int rc;

    if (!t->has_primary || !t->ascii_size) {
        return FONT_OK;
    }
    for (uint32_t cp = TYPE_ASCII_LO; cp <= TYPE_ASCII_HI; cp++) {
        if (!t->fixed_set[cp - TYPE_ASCII_LO] && (rc = FontTypeRasterizeFixed(t, cp, (int)(cp - TYPE_ASCII_LO)))) {
            return rc;
        }
    }
    return FONT_OK;
}

static void
FontTypeClearAtlas(type_context *t)
{
    FontTypeResetGlyphCaches(t);
    FontTypeWarmAscii(t);
}

static inline uint16_t
FontTypeSize(float size_px)
{
    float r = roundf(size_px);

    return (uint16_t)(r < 1 ? 1 : r > UINT16_MAX ? UINT16_MAX : r);
}

static int
FontTypeEnsureSize(type_context *t, uint16_t size_u)
{
    int rc;

    if (size_u == t->ascii_size) {
        return FONT_OK;
    }
    if (!t->has_primary) {
        return FONT_INVALID;
    }
    if ((rc = FontTypeLayout(t, size_u))) {
        t->ascii_size = 0;
        return rc;
    }
    memset(t->fixed_set, 0, sizeof t->fixed_set);
    t->ascii_size = size_u;
    return FontTypeWarmAscii(t);
}

static inline bool
FontTypeCached(type_context *t, uint64_t key, glyph *out)
{
    uint32_t slot = GlyphCacheLookup(&t->cache, key);

    if (slot) {
        *out = t->cache_glyphs[slot];
        return true;
    }
    slot = GlyphCacheLookup(&t->color_cache, key);
    if (slot) {
        *out = t->color_glyphs[slot];
        return true;
    }
    return false;
}

static bool
FontTypePeekGlyph(type_context *t, uint32_t cp, float size_px, font_style style, glyph *out)
{
    uint16_t size_u, gid;
    font_id id;
    int fixed;

    if (size_px <= 0) {
        return false;
    }
    size_u = FontTypeSize(size_px);
    if (size_u != t->ascii_size) {
        return false;
    }
    fixed = FontTypeFixedSlot(cp, style);
    if (fixed >= 0) {
        *out = t->fixed[fixed];
        return t->fixed_set[fixed];
    }
    return !FontTypeResolveMemo(t, cp, style, &id, &gid) && FontTypeCached(t, FontTypeCacheKey(id, gid, size_u, style), out);
}

static int
FontTypeGlyph(type_context *t, uint32_t cp, float size_px, font_style style, glyph *out)
{
    uint16_t size_u = FontTypeSize(size_px), gid;
    font_id id;
    uint64_t key;
    int fixed = FontTypeFixedSlot(cp, style), rc;

    if (!(size_px > 0)) {
        return FONT_INVALID;
    }
    if ((rc = FontTypeEnsureSize(t, size_u))) {
        return rc;
    }
    if (fixed >= 0) {
        if (t->fixed_set[fixed]) {
            t->stats.hits++;
            *out = t->fixed[fixed];
            return FONT_OK;
        }
        if ((rc = FontTypeRasterizeFixed(t, cp, fixed))) {
            return rc;
        }
        *out = t->fixed[fixed];
        return FONT_OK;
    }
    if ((rc = FontTypeResolveMemo(t, cp, style, &id, &gid))) {
        return rc;
    }
    key = FontTypeCacheKey(id, gid, size_u, style);
    if (FontTypeCached(t, key, out)) {
        t->stats.hits++;
        return FONT_OK;
    }
    return FontTypeRasterizeAt(t, id, gid, size_u, style, -1, out);
}

static bool
FontTypeGlyphFor(type_context *t, uint32_t cp, float size_px, font_style style, glyph *out)
{
    return FontTypePeekGlyph(t, cp, size_px, style, out) || !FontTypeGlyph(t, cp, size_px, style, out);
}

static bool
FontTypeEmojiGlyphFor(type_context *t, uint32_t cp, float size_px, glyph *out)
{
    uint16_t size_u = FontTypeSize(size_px);

    if (!(size_px > 0) || FontTypeEnsureSize(t, size_u)) {
        return false;
    }
    for (size_t i = 0; i < t->lazy_len; i++) {
        bool found;
        font_id id;
        uint16_t gid;
        uint64_t key;

        if (!t->lazy_fonts[i].options.emoji_only) {
            continue;
        }
        if (FontTypeLoadLazy(t, i, &found, &id)) {
            return false;
        }
        if (!found || !(gid = FontTypeDrawableGlyph(t, id, cp))) {
            continue;
        }
        key = FontTypeCacheKey(id, gid, size_u, 0);
        return FontTypeCached(t, key, out) || !FontTypeRasterizeAt(t, id, gid, size_u, 0, -1, out);
    }
    return FontTypeGlyphFor(t, cp, size_px, 0, out);
}

static int
FontTypeMetrics(const type_context *t, float size_px, font_metrics *out)
{
    if (!t->has_primary) {
        return FONT_INVALID;
    }
    *out = FontMetrics(&t->faces[t->primary].font, size_px);
    return FONT_OK;
}

static bool
FontTypeCellMetrics(type_context *t, float size_px, cell_metrics *out)
{
    font_metrics m;
    glyph g;
    float w, h;

    if (FontTypeMetrics(t, size_px, &m) || FontTypeGlyph(t, 'M', size_px, 0, &g)) {
        return false;
    }
    w = ceilf(g.advance);
    h = ceilf(m.ascender - m.descender + m.line_gap);
    *out = (cell_metrics){
        .w = w < 1 ? 1 : (uint32_t)w,
        .h = h < 1 ? 1 : (uint32_t)h,
        .baseline = roundf(m.ascender),
    };
    return true;
}

static void
FontFileFree(fontfile *f)
{
    free(f->bytes);
    *f = (fontfile){ 0 };
}

static int
FontFileRead(str path, fontfile *out)
{
    char z[SPAWN_PATH_MAX];

    *out = (fontfile){ 0 };
    if (!StrToCstr(path, z, sizeof z)) {
        return FONT_INVALID;
    }
    out->bytes = PlatformFileRead(z, FONTFILE_MAX_BYTES, &out->len);
    return out->bytes ? FONT_OK : FONT_NOT_FOUND;
}

static int
FontFileNative(const str *family, font_style style, bool exact, fontfile *out)
{
    char name[256];

    *out = (fontfile){ 0 };
    if (family && !StrToCstr(*family, name, sizeof name)) {
        return FONT_INVALID;
    }
    out->bytes = PlatformFontLoad(family ? name : NULL, style & FONT_STYLE_BOLD, style & FONT_STYLE_ITALIC, exact,
                                  FONTFILE_MAX_BYTES, &out->len, &out->index);
    return out->bytes ? FONT_OK : FONT_NOT_FOUND;
}

static const font_fallback *
FontSourceFallbacks(size_t *len)
{
#if defined(_WIN32)
    static const font_fallback list[] = {
        { "Segoe UI Emoji", true },
        { "Segoe UI Symbol", false },
        { "Microsoft YaHei", false },
        { "Malgun Gothic", false },
    };
#elif defined(__APPLE__)
    static const font_fallback list[] = {
        { "Apple Color Emoji", true },
        { "Apple Symbols", false },
        { "PingFang SC", false },
    };
#else
    static const font_fallback list[] = {
        { "Noto Color Emoji", true },   { "DejaVu Sans Mono", false },    { "Noto Sans Symbols", false },
        { "Noto Sans Symbols 2", false }, { "Noto Sans CJK JP", false },
    };
#endif

    *len = sizeof list / sizeof list[0];
    return list;
}

static int
FontSourceLoadFamily(str family, font_style style, bool exact, loaded_font *out)
{
    bool system = !exact && StrEq(family, STR(FONTSOURCE_DEFAULT_FAMILY));
    fontfile file;
    int rc = FontFileNative(system ? NULL : &family, style, exact, &file);

    if (rc) {
        return rc;
    }
    *out = (loaded_font){ .bytes = file.bytes, .len = file.len, .index = file.index };
    return FONT_OK;
}

static int
FontSourceBind(type_context *t, font_request request)
{
    static const font_style styles[] = { FONT_STYLE_BOLD, FONT_STYLE_ITALIC, FONT_STYLE_BOLD | FONT_STYLE_ITALIC };
    str family = request.family ? *request.family : STR(FONTSOURCE_DEFAULT_FAMILY);
    loaded_font primary = { 0 };
    const font_fallback *builtin;
    size_t builtin_len;
    int rc;

    FontTypeClearFonts(t);
    if (request.file) {
        fontfile file;

        if ((rc = FontFileRead(*request.file, &file))) {
            return rc;
        }
        primary = (loaded_font){ .bytes = file.bytes, .len = file.len };
    } else if ((rc = FontSourceLoadFamily(family, 0, false, &primary))) {
        return rc;
    }
    if ((rc = FontTypeAddOwnedFont(t, primary, (face_options){ 0 }, NULL))) {
        return rc;
    }
    if (!request.file) {
        for (size_t i = 0; i < 3; i++) {
            if ((rc = FontTypeAddLazyFont(t, family, (face_options){ .style = styles[i] }, false, FontSourceLoadFamily))) {
                return rc;
            }
        }
    }
    for (size_t i = 0; i < request.fallbacks_len; i++) {
        if ((rc = FontTypeAddLazyFont(t, request.fallbacks[i], (face_options){ 0 }, true, FontSourceLoadFamily))) {
            return rc;
        }
    }
    builtin = FontSourceFallbacks(&builtin_len);
    for (size_t i = 0; i < builtin_len; i++) {
        face_options o = { .emoji_only = builtin[i].emoji_only };

        if ((rc = FontTypeAddLazyFont(t, StrCstr(builtin[i].name), o, true, FontSourceLoadFamily))) {
            return rc;
        }
    }
    return FONT_OK;
}

static bool
FontSourceTick(bool idle)
{
    (void)idle;
    return false;
}
