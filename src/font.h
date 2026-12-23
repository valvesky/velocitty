#pragma once

#define STBTT_STATIC
#include <stb_truetype.h>

#include "allocators.h"
#include "glyph_atlas.h"
#include "glyph_cache.h"
#include "unicode.h"

#define FONT_OK                 0
#define FONT_INVALID            1
#define FONT_GLYPH_NOT_FOUND    2
#define FONT_OUT_OF_MEMORY      3
#define FONT_NOT_FOUND          4
#define FONT_STYLE_BOLD         1
#define FONT_STYLE_ITALIC       2
#define FONT_COLR_FOREGROUND    0xFFFF
#define FONT_MAX_COLOR_SIDE     512
#define FONT_SBIX_MAX_STRIKES   256
#define FONT_SBIX_MAX_DUPES     32
#define FONT_SBIX_MAX_IMAGE     (32 << 20)
#define TYPE_ASCII_LO           32
#define TYPE_ASCII_HI           126
#define TYPE_ASCII_N            (TYPE_ASCII_HI - TYPE_ASCII_LO + 1)
#define TYPE_FIXED_N            (TYPE_ASCII_N + 1)
#define TYPE_MEMO_N             4096
#define TYPE_FILES_RESERVE      ((size_t)8 << 30) /* of addresses, for font files */
#define TYPE_GLYPHS_RESERVE     ((size_t)2 << 30)
#define TYPE_LIST_RESERVE       ((size_t)64 << 20)
#define TYPE_RESERVE            ((size_t)13 << 30) /* for all of a type_context */
#define TYPE_NAME_MAX           256
#define TYPE_MIN_MONO_TILES     64
#define TYPE_MIN_COLOR_TILES    16
#define FONTSOURCE_DEFAULT_FAMILY "monospace"

#if defined(__APPLE__)
#define FONTFILE_MAX_BYTES (512 << 20)
#else
#define FONTFILE_MAX_BYTES (64 << 20)
#endif

typedef uint8_t font_style;

typedef struct {
    uint16_t width;
    uint16_t height;
    int16_t  bearing_x;
    int16_t  bearing_y;
    float    advance;
    uint8_t *pixels;
    bool     color;
} glyph_bitmap;

typedef struct {
    const uint8_t *ptr;
    size_t         len;
} sfnt_table;

typedef struct {
    uint16_t   units_per_em;
    int16_t    ascender;
    int16_t    descender;
    int16_t    line_gap;
    uint16_t   num_glyphs;
    uint16_t   num_h_metrics;
    sfnt_table hmtx;
} hmetrics;

typedef struct {
    uint8_t *pixels;
    uint16_t width;
    uint16_t height;
} rgba_image;

typedef struct {
    sfnt_table cmap;
    sfnt_table cblc;
    sfnt_table cbdt;
    uint8_t    ppem;
    uint16_t   strike_start;
    uint16_t   strike_end;
    uint32_t   index_array_off;
    uint32_t   index_subtables;
} cbdt_font;

typedef struct {
    sfnt_table sbix;
    sfnt_table cmap;
    hmetrics   metrics;
    uint16_t   num_strikes;
} sbix_font;

typedef struct {
    sfnt_table png;
    int16_t    x;
    int16_t    y;
    uint16_t   ppem;
} sbix_image;

typedef struct {
    sfnt_table base_records;
    sfnt_table layer_records;
    sfnt_table palette;
} colr_font;

typedef struct {
    sfnt_table records;
    sfnt_table palette;
} colr_layers;

typedef struct {
    float    ascender;
    float    descender;
    float    line_gap;
    uint16_t units_per_em;
} font_metrics;

typedef struct {
    int32_t  x0;
    int32_t  y0;
    uint16_t w;
    uint16_t h;
} font_box;

typedef struct {
    const uint8_t *bytes;
    size_t         len;
    uint32_t       index;
    hmetrics       hmetrics;
    stbtt_fontinfo info;
    bool           outline;
    bool           has_cbdt;
    cbdt_font      cbdt;
    bool           has_sbix;
    sbix_font      sbix;
    bool           has_colr;
    colr_font      colr;
} font;

typedef uint32_t font_id;

typedef struct {
    uint32_t   index;
    font_style style;
    bool       emoji_only;
} face_options;

typedef struct {
    uint32_t atlas_width;
    uint32_t atlas_height;
    uint32_t cache_capacity;
} type_options;

typedef struct {
    font_id  font_id;
    uint16_t glyph_id;
    float    advance;
    float    bearing_x;
    float    bearing_y;
    uint16_t width;
    uint16_t height;
    uint16_t atlas_x;
    uint16_t atlas_y;
    bool     color;
} glyph;

typedef struct {
    font_id    id;
    font       font;
    font_style style;
} face;

typedef struct {
    uint64_t hits;
    uint64_t misses;
} glyph_stats;

typedef struct {
    const uint8_t *bytes;
    size_t         len;
    uint32_t       index;
} loaded_font;

/* Reads the file into files, even if it fails. */
typedef int (*font_loader)(str name, font_style style, bool exact, arena *files, loaded_font *out);

typedef struct {
    uint32_t w;
    uint32_t h;
    float    baseline;
} cell_metrics;

typedef struct {
    char         name[TYPE_NAME_MAX];
    face_options options;
    bool         exact;
    font_loader  loader;
    bool         attempted;
    bool         has_id;
    font_id      id;
} lazy_font;

typedef struct {
    uint32_t key;
    font_id  id;
    uint16_t gid;
} type_memo;

typedef struct {
    face        *faces;
    size_t       faces_len;
    lazy_font   *lazy_fonts;
    size_t       lazy_len;
    arena        faces_memory;
    arena        lazy_memory;
    arena        files;
    arena        scratch; /* for a glyph on its way to an atlas */
    bool         has_primary;
    font_id      primary;
    int32_t      bold;
    int32_t      italic;
    int32_t      bold_italic;
    type_options options;
    arena        glyphs; /* These six, for ascii_size. */
    glyph_atlas *atlas;
    glyph_atlas *color_atlas; /* NULL until a glyph has colour. */
    glyph_cache *cache;
    glyph_cache *color_cache;
    glyph       *cache_glyphs;
    glyph       *color_glyphs;
    glyph        fixed[TYPE_FIXED_N];
    bool         fixed_set[TYPE_FIXED_N];
    uint16_t     ascii_size;
    glyph_stats  stats;
    type_memo    resolve_memo[TYPE_MEMO_N];
} type_context;

typedef struct {
    const char *name;
    bool        emoji_only;
} font_fallback;

typedef struct {
    const str *family;
    const str *file;
    const str *fallbacks;
    size_t     fallbacks_len;
    bool       cache;
} font_request;

static bool FontSfntReadU16(sfnt_table t, size_t at, uint16_t *out);
static bool FontSfntReadU32(sfnt_table t, size_t at, uint32_t *out);
static bool FontSfntFindTable(const uint8_t *bytes, size_t len, size_t offset, const char tag[4], sfnt_table *out);
static uint16_t FontSfntCmapLookup(sfnt_table cmap, uint32_t cp);
static int FontSfntScaleRgba(const uint8_t *src, uint32_t sw, uint32_t sh, float scale, arena *a, rgba_image *out);
static bool FontHMetricsParse(const uint8_t *bytes, size_t len, size_t offset, hmetrics *out);
static uint16_t FontHMetricsAdvance(const hmetrics *m, uint16_t gid);
static bool FontCbdtParse(const uint8_t *bytes, size_t len, size_t offset, cbdt_font *out);
static uint16_t FontCbdtGlyphIndex(const cbdt_font *f, uint32_t cp);
static bool FontCbdtHasBitmap(const cbdt_font *f, uint16_t gid);
static int FontCbdtRasterize(const cbdt_font *f, uint16_t gid, float size_px, arena *a, glyph_bitmap *out);
static bool FontSbixParse(const uint8_t *bytes, size_t len, size_t offset, hmetrics metrics, sbix_font *out);
static uint16_t FontSbixGlyphIndex(const sbix_font *f, uint32_t cp);
static bool FontSbixHasBitmap(const sbix_font *f, uint16_t gid);
static int FontSbixRasterize(const sbix_font *f, uint16_t gid, float size_px, arena *a, glyph_bitmap *out);
static bool FontColrParse(const uint8_t *bytes, size_t len, size_t offset, colr_font *out);
static bool FontColrLayers(const colr_font *f, uint16_t gid, colr_layers *out);
static size_t FontColrLayerCount(const colr_layers *l);
static void FontColrLayer(const colr_layers *l, size_t i, uint16_t *glyph_id, uint16_t *palette_index);
static void FontColrColor(const colr_layers *l, uint16_t palette_index, const uint8_t fg[4], uint8_t out[4]);
static void FontColrComposite(uint8_t *dst, size_t dw, const uint8_t *cover, size_t w, size_t h, size_t x, size_t y, const uint8_t rgba[4]);
static int FontOpen(font *f, const uint8_t *bytes, size_t len, uint32_t index);
static font_metrics FontMetrics(const font *f, float size_px);
static int FontAdvanceWidth(const font *f, uint16_t gid, uint16_t *out);
static uint16_t FontGlyphIndex(const font *f, uint32_t cp);
static bool FontHasDrawable(const font *f, uint16_t gid);
static int FontRasterize(const font *f, uint16_t gid, float size_px, arena *a, glyph_bitmap *out);
static int FontRasterizeInto(const font *f, uint16_t gid, float size_px, uint8_t *dst, size_t stride, uint16_t max_w, uint16_t max_h, arena *a,
                             glyph_bitmap *out);
static type_options FontTypeDefaultOptions(void);
static type_context *FontTypePlaceInMemory(type_options options, arena *memory);
static void FontTypeClearFonts(type_context *t);
static int FontTypeAddFont(type_context *t, const uint8_t *bytes, size_t len, face_options options, font_id *out);
static void FontTypeAddLazyFont(type_context *t, str name, face_options options, bool exact, font_loader loader);
static bool FontTypeCellMetrics(type_context *t, float size_px, cell_metrics *out);
static int FontTypeMetrics(const type_context *t, float size_px, font_metrics *out);
static int FontTypeWarmAscii(type_context *t);
static void FontTypeClearAtlas(type_context *t);
static bool FontTypePeekGlyph(type_context *t, uint32_t cp, float size_px, font_style style, glyph *out);
static bool FontTypeGlyphFor(type_context *t, uint32_t cp, float size_px, font_style style, glyph *out);
static bool FontTypeEmojiGlyphFor(type_context *t, uint32_t cp, float size_px, glyph *out);
static int FontTypeGlyph(type_context *t, uint32_t cp, float size_px, font_style style, glyph *out);
static int FontFileRead(str path, arena *files, loaded_font *out);
static int FontFileNative(const str *family, font_style style, bool exact, arena *files, loaded_font *out);
static const font_fallback *FontSourceFallbacks(size_t *len);
static int FontSourceBind(type_context *t, font_request request);
static bool FontSourceTick(bool idle);
