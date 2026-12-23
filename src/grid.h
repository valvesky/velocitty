#pragma once
/*
Grid of cells that is displayed on the screen.
*/
#include "color.h"
#include "hashmap.h"
#include "platform.h"

#define CLUSTER_BASE           0x110000u
#define CLUSTERS_MAX_LEN       32
#define CLUSTERS_DEFAULT_LIMIT (1u << 12)
#define CLUSTERS_MAX_IDS       ((1u << 21) - CLUSTER_BASE)
#define STYLES_DEFAULT_LIMIT   (1u << 16)
#define STYLES_MAX_IDS         (1u << 26) /* The map of more would outgrow STYLES_RESERVE. */
#define STYLES_RESERVE         ((size_t)4 << 30) /* of addresses, for each of its arrays */
#define GRID_LINES_RESERVE     ((size_t)8 << 30) /* of addresses, for either half of its lines */
#define STYLES_CACHE_BITS      5
#define STYLES_CACHE_LEN       (1u << STYLES_CACHE_BITS)
#define GRID_FULL_EXTENT       UINT16_MAX
#define GRID_NO_OFFSET         (-1)
#define ATTR_BOLD              0x0001u
#define ATTR_DIM               0x0002u
#define ATTR_ITALIC            0x0004u
#define ATTR_INVERSE           0x0008u
#define ATTR_HIDDEN            0x0010u
#define ATTR_STRIKETHROUGH     0x0020u
#define ATTR_BLINK             0x0040u
#define ATTR_LINK              0x0080u
#define ATTR_UL_COLOR          0x0100u
#define ATTR_UNDERLINE         0x0E00u
#define ATTR_UNDERLINE_SHIFT   9
#define ATTR_FG_EXPLICIT       0x1000u
#define ATTR_BG_EXPLICIT       0x2000u

typedef struct {
    color fg;
    color bg;
    color cursor;
    color palette[16];
} color_scheme;

typedef enum {
    UNDERLINE_NONE,
    UNDERLINE_SINGLE,
    UNDERLINE_DOUBLE,
    UNDERLINE_CURLY,
    UNDERLINE_DOTTED,
    UNDERLINE_DASHED,
} underline;

typedef uint16_t attrs;

typedef struct {
    color   fg;
    color   bg;
    attrs   attrs;
    rgb     ul;
    int16_t fg_index;
} pen;

typedef struct {
    color    fg;
    color    bg;
    rgb      ul;
    uint8_t  image_hi;
    attrs    attrs;
    uint16_t image_lo;
} style;

typedef uint32_t style_id;

typedef struct {
    uint32_t codepoint;
    style_id style;
} cell;

typedef struct {
    uint32_t off;
    uint32_t len;
} cluster_span;

typedef struct {
    arena         cps_memory;
    arena         spans_memory;
    uint32_t     *cps;
    cluster_span *spans;
    size_t        cps_len;
    size_t        spans_len;
    hashmap      *map;
    uint32_t      limit;
} clusters;

typedef struct {
    uint64_t lo;
    uint64_t hi;
    style_id id;
} styles_entry;

typedef struct {
    cell     *cells;
    size_t    cells_len;
    uint64_t *tail;
    size_t    tail_len;
} styles_root;

typedef struct {
    arena        list_memory;
    arena        map_memory; /* for both maps */
    style       *list;
    size_t       list_len;
    hashmap     *map;
    uint32_t     limit;
    uint32_t     gen;
    styles_entry cache[STYLES_CACHE_LEN];
    styles_entry last;
    styles_root  roots[2];
    clusters     clusters;
} styles;

typedef struct {
    uint16_t row;
    uint16_t col;
} cursor;

/* A place that stays with its text when lines wrap anew. */
typedef struct {
    int64_t  row;
    int32_t  col;
    bool     wrap_pending;
    int64_t  offset;
    uint32_t mapped_row;
    uint16_t mapped_col;
    int64_t  outside_rows;
    bool     mapped;
} grid_anchor;

/* Lines that were wrapped anew. */
typedef struct {
    arena   *cells;
    arena    wraps;
    uint32_t rows;
    uint16_t cols;
    cell     blank;
} grid_reflow;

typedef struct {
    uint16_t cols;
    uint16_t rows;
    uint32_t scrollback; /* the lines to keep, with those on screen */
    styles  *styles;
    uint8_t  slot;
} grid_params;

typedef struct {
    cell     *cells;
    uint32_t *starts;
    uint8_t  *wraps;
    uint16_t *extent;
    uint64_t *tail;
    styles   *styles;
    uint8_t   slot;
    uint16_t  width;
    uint16_t  height;
    bool      lazy_clear;
    bool      keep_top_on_grow;
    uint32_t  cap;
    uint32_t  head;
    uint32_t  used;
    uint64_t  base;
    uint32_t  scroll;
    cursor    cursor;
    bool      wrap_pending;
    pen       pen;
    struct {
        cursor cursor;
        bool   wrap_pending;
        pen    pen;
    } saved;
    uint16_t scroll_top;
    uint16_t scroll_bottom;
    uint32_t scrollback;
    arena    lines[2]; /* One of them holds the arrays, until a resize moves them to the other. */
    int      lines_now;
} grid;

static const color vga_palette[16];
static color GridColorSchemeColor(const color_scheme *s, uint8_t i);
static void GridColorSchemeDefault(color_scheme *s);
static bool GridColorSchemeDark(const color_scheme *s);
static pen GridPenOf(const color_scheme *s);
static bool GridStyleEqual(style a, style b);
static underline GridAttrsUnderline(attrs a);
static attrs GridAttrsWithUnderline(attrs a, underline u);
static uint32_t GridStyleImage(style s);
static void GridStyleSetImage(style *s, uint32_t image);
static uint32_t GridStyleLinkId(style s);
static uint32_t GridStylePlaceholderImage(style s);
static bool GridCellIsCluster(cell c);
static void GridFillCells(cell *dst, size_t n, cell value);
static uint32_t GridGrownLimit(uint32_t limit, uint32_t live, uint32_t max);
static const uint32_t *GridClustersGet(const clusters *c, uint32_t id, size_t *len);
static styles *GridStylesPlaceInMemory(arena *memory);
static const uint32_t *GridStylesText(const styles *s, cell c, uint32_t *one, size_t *len);
static uint32_t GridStylesBase(const styles *s, cell c);
static uint32_t GridStylesInternCluster(styles *s, const uint32_t *cps, size_t len);
static void GridStylesCompactClusters(styles *s);
static style GridStylesGet(const styles *s, style_id id);
static style GridStylesOf(const styles *s, cell c);
static style_id GridStylesIntern(styles *s, style st);
static void GridStylesCompact(styles *s);
static void GridStylesRecolor(styles *s, void *ctx, void (*f)(void *ctx, style *st));
static void GridStylesForEachCell(const styles *s, void *ctx, void (*f)(void *ctx, cell c));
static void GridPlaceInMemory(grid_params params, grid *g, arena *lines);
static void GridNoteWrite(grid *g, uint16_t row, uint16_t end);
static void GridSetRowWrap(grid *g, uint16_t row, bool wrapped);
static void GridResize(grid *g, uint16_t cols, uint16_t rows, bool primary, grid_anchor *anchors, size_t anchors_len);
static void GridReset(grid *g, const color_scheme *s);
static uint32_t GridLineIndex(const grid *g, uint32_t row);
static cell *GridGetCell(grid *g, uint16_t row, uint16_t col);
static cell *GridCellPtr(grid *g, uint16_t row, uint16_t col);
static cell GridCellAt(const grid *g, uint16_t row, uint16_t col);
static cell *GridRow(grid *g, uint16_t row);
static const cell *GridRowConst(const grid *g, uint16_t row);
static const cell *GridViewRow(const grid *g, uint16_t row);
static cell GridViewCellAt(const grid *g, uint16_t row, uint16_t col);
static bool GridViewRowWrapped(const grid *g, uint16_t row);
static void GridHistoryScrollUp(grid *g, uint16_t n);
static style GridBlankStyle(const grid *g);
static cell GridBlankCell(const grid *g);
static void GridClearRange(grid *g, uint16_t row, uint16_t start_col, uint16_t end_col);
static void GridInsertCells(grid *g, uint16_t row, uint16_t col, uint16_t count);
static void GridDeleteCells(grid *g, uint16_t row, uint16_t col, uint16_t count);
static void GridScrollUp(grid *g, uint16_t top, uint16_t bottom, uint16_t n);
static void GridScrollDown(grid *g, uint16_t top, uint16_t bottom, uint16_t n);
static bool GridFullRegion(const grid *g);
static void GridSaveCursor(grid *g);
static void GridRestoreCursor(grid *g);
