#pragma once
/*
Blit glyphs to the screen.
And draw other things.
*/

#include "font.h"
#include "vt.h"

#define HUD_GRID      0xFF3A3A3Au
#define HUD_WRAP      0xFF00E5FFu
#define HUD_LCF       0xFFFF00FFu
#define HUD_CURSOR    0xFF00FF66u
#define HUD_DIRTY     0xFFFF8800u
#define HUD_REGION    0xFFFFFF00u
#define HUD_WIDE      0xFF3366FFu
#define HUD_BG        0xE0101018u
#define HUD_FG        0xFFFFFFFFu
#define LINK_SET_MAX  256
#define DRAW_MAX_ROWS 512
#define DRAW_SCROLL_TRIES 4
#define BOX_BDL       (1u << 8)
#define BOX_BDA       (1u << 9)
#define BOX_BBD       (1u << 10)
#define BOX_BBL       (2u << 10)
#define BOX_BBU       (3u << 10)
#define BOX_BBR       (4u << 10)
#define BOX_BBQ       (5u << 10)
#define BOX_BRL       (6u << 10)
#define BOX_BBS       (1u << 14)
#define BOX_BDB       (1u << 15)
#define BOX_LL        (1u << 0)
#define BOX_LU        (1u << 1)
#define BOX_LR        (1u << 2)
#define BOX_LD        (1u << 3)
#define BOX_LH        (BOX_LL + BOX_LR)
#define BOX_LV        (BOX_LU + BOX_LD)
#define BOX_DL        (1u << 4)
#define BOX_DU        (1u << 5)
#define BOX_DR        (1u << 6)
#define BOX_DD        (1u << 7)
#define BOX_DH        (BOX_DL + BOX_DR)
#define BOX_DV        (BOX_DU + BOX_DD)
#define BOX_HL        (BOX_LL + BOX_DL)
#define BOX_HU        (BOX_LU + BOX_DU)
#define BOX_HR        (BOX_LR + BOX_DR)
#define BOX_HD        (BOX_LD + BOX_DD)
#define BOX_HH        (BOX_HL + BOX_HR)
#define BOX_HV        (BOX_HU + BOX_HD)
#define BOX_QTL       (1u << 0)
#define BOX_QTR       (1u << 1)
#define BOX_QBL       (1u << 2)
#define BOX_QBR       (1u << 3)

typedef struct {
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
} clip;

typedef struct {
    uint16_t col;
    uint16_t row;
} sel_point;

typedef enum {
    SEL_CELL,
    SEL_WORD,
    SEL_LINE,
} sel_kind;

typedef struct {
    bool      on;
    sel_point a;
    sel_point b;
    sel_point anchor;
    sel_kind  kind;
} selection;

typedef struct {
    uint32_t lo;
    uint32_t hi;
} link_span;

typedef struct {
    link_span spans[LINK_SET_MAX];
    uint16_t  n;
} link_set;

typedef enum {
    DRAW_SHIFT_UP,
    DRAW_SHIFT_DOWN,
} draw_shift;

typedef struct {
    uint32_t image;
    uint32_t row;
    uint32_t col;
} draw_placeholder;

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    uint32_t ax;
    uint32_t ay;
} draw_glyph_rect;

typedef struct {
    uint64_t q;
    uint64_t rem;
    uint64_t q_step;
    uint64_t r_step;
    uint64_t den;
} draw_step;

typedef struct {
    color fg;
    color bg;
} draw_colors;

typedef struct {
    uint16_t start;
    uint16_t end;
} draw_run;

typedef struct {
    type_context *fonts;
    float         size_px;
    float         baseline;
} glyphs;

typedef struct {
    uint32_t       width;
    uint32_t       height;
    uint32_t      *pixels;
    cell          *prev;
    size_t         prev_len;
    const styles  *prev_styles;
    uint32_t       prev_gen;
    bool           prev_reverse;
    uint16_t       prev_cols;
    uint16_t       prev_rows;
    cursor         prev_cursor;
    bool           prev_cursor_on;
    cursor_style   prev_cursor_style;
    uint32_t       dirty_y;
    uint32_t       dirty_h;
    bool           dirty_full;
    selection      prev_sel;
    bool           prev_img_rows[DRAW_MAX_ROWS];
    uint32_t       prev_link_rows[DRAW_MAX_ROWS];
    link_set       prev_links;
    bool           prev_wraps[DRAW_MAX_ROWS];
    uint64_t       prev_img_sig;
    uint8_t        prev_img_which;
    int64_t        prev_img_base;
} frame;

typedef struct {
    uint32_t *pixels;
    uint32_t  width;
    uint32_t  height;
    uint32_t  stride;
} present_target;

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} present_origin;

typedef enum {
    SHOWN_NONE,
    SHOWN_ALL,
    SHOWN_ROWS,
} shown_kind;

typedef struct {
    shown_kind kind;
    uint32_t   y;
    uint32_t   h;
} shown;

typedef struct {
    uint32_t *pixels;
    uint32_t  dst_w;
    uint32_t  dst_h;
    uint32_t  stride;
    uint32_t  src_w;
    uint32_t  src_h;
    uint32_t  bg;
    bool      force;
} presenter;

static bool DrawBoxPaint(uint32_t *pixels, uint32_t stride, uint32_t height, int32_t x, int32_t y, uint32_t w, uint32_t h,
                     uint32_t fg, uint32_t bg, clip c, uint32_t cp, bool bold);
static void DrawHudPut(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x, int32_t y, uint32_t color);
static void DrawHudHline(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t x1, int32_t y, uint32_t color);
static void DrawHudVline(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x, int32_t y0, int32_t y1, uint32_t color);
static void DrawHudRect(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t y0, int32_t w, int32_t h, uint32_t color);
static void DrawHudFill(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t y0, int32_t w, int32_t h, uint32_t color);
static void DrawHudText(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t y0, str s, uint32_t color);
static int32_t DrawHudTextWidth(str s);
static uint32_t DrawSelPointIdx(sel_point p, uint16_t cols);
static void DrawSelClear(selection *s);
static void DrawSelBegin(selection *s, uint16_t col, uint16_t row);
static void DrawSelExtend(selection *s, uint16_t col, uint16_t row);
static void DrawSelGrab(selection *s, const vt_state *vt, uint16_t col, uint16_t row, sel_kind kind);
static void DrawSelDrag(selection *s, const vt_state *vt, uint16_t col, uint16_t row);
static void DrawSelBounds(const selection *s, uint16_t cols, sel_point *lo, sel_point *hi);
static bool DrawSelContains(const selection *s, uint16_t col, uint16_t row, uint16_t cols);
static bool DrawSelCoversRow(const selection *s, uint16_t row, uint16_t cols);
static bool DrawSelOverlapsRows(const selection *s, uint16_t start, uint16_t end, uint16_t cols);
static selection DrawSelSpanAt(const vt_state *vt, uint16_t col, uint16_t row, sel_kind kind);
static selection DrawSelWordAt(const vt_state *vt, uint16_t col, uint16_t row);
static selection DrawSelLineAt(const vt_state *vt, uint16_t row);
static selection DrawSelCellAt(uint16_t col, uint16_t row);
static char *DrawSelCopy(const vt_state *vt, const selection *s, size_t *len);
static bool DrawLinkSpanContains(link_span s, uint32_t i);
static bool DrawLinkSetAt(const link_set *set, uint32_t i, link_span *out);
static void DrawLinkSetRowSigs(const link_set *set, uint16_t cols, uint32_t *out, uint32_t n);
static void DrawLinkScan(const vt_state *vt, link_set *out);
static void DrawLinkUpdate(const vt_state *vt, const link_set *prev, int32_t scroll, bool *dirty, const bool *old_wraps, link_set *out);
static bool DrawLinkFind(const vt_state *vt, uint16_t col, uint16_t row, link_span *out);
static bool DrawLinkTargetAt(const vt_state *vt, uint16_t col, uint16_t row, char *buf, size_t cap, str *out);
static bool DrawLinkUrl(const vt_state *vt, link_span span, char *buf, size_t cap, str *out);
static bool DrawLinkText(const vt_state *vt, link_span span, char *buf, size_t cap, str *out);
static glyphs DrawGlyphsOf(type_context *fonts, float size_px);
static int DrawFrameOf(frame *f, const vt_state *vt);
static int DrawFrameInit(frame *f, uint32_t width, uint32_t height);
static void DrawFrameFree(frame *f);
static int DrawFrameFit(frame *f, const vt_state *vt);
static int DrawFrameResize(frame *f, uint32_t width, uint32_t height);
static bool DrawFrameDamaged(const frame *f);
static bool DrawFrameDamage(const frame *f, uint32_t *y, uint32_t *h);
static void DrawFrameInvalidate(frame *f);
static uint32_t DrawFramePack(color c);
static void DrawFrame(frame *f, vt_state *vt, glyphs g, selection sel);
static uint32_t DrawPadColor(const vt_state *vt);
static present_origin DrawPresentOrigin(present_target t, const frame *f);
static shown DrawPresenterUpdate(presenter *p, present_target dst, const frame *f, uint32_t bg);
