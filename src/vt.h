#pragma once

#include "graphics.h"
#include "ring.h"
#include "unicode.h"

#if defined(DEBUG)
#define DEBUG_LIVE 1
#else
#define DEBUG_LIVE 0
#endif

#define HYPERLINKS_MIN_ENTRIES       4096
#define HYPERLINKS_MAX_ENTRIES       (1 << 16)
#define HYPERLINKS_MAX_BYTES         (8 << 20)
#define HYPERLINKS_MAX_URI           URI_MAX_LEN
#define HYPERLINKS_RESERVE           ((size_t)64 << 20) /* of addresses, for each of its arrays */
#define VT_MAX_CELLS                 (1 << 16) /* in a row or column */
#define VT_DEFAULT_SCROLLBACK        1000
#define VT_TEXT_MAX                  1024 /* Longer titles are cut. */
#define VT_TITLE_STACK_MAX           128
#define VT_TEXT_RESERVE              ((size_t)1 << 30) /* of addresses, for replies and what is copied */
#define VT_DEFAULT_MODIFY_OTHER_KEYS 1
#define KITTY_KEYS_DISAMBIGUATE      0x1
#define KITTY_KEYS_ALL_KEYS          0x8
#define KITTY_KEYS_SUPPORTED         (KITTY_KEYS_DISAMBIGUATE | KITTY_KEYS_ALL_KEYS)

typedef enum {
    CHARSET_ASCII,
    CHARSET_DEC_SPECIAL,
} charset;

typedef struct {
    charset g[4];
    uint8_t gl;
    int8_t  single;
} charsets;

typedef struct {
    bool grid   : 1;
    bool wrap   : 1;
    bool lcf    : 1;
    bool cursor : 1;
    bool dirty  : 1;
    bool region : 1;
    bool wide   : 1;
    bool hud    : 1;
} debug_overlay;

typedef struct {
    debug_overlay overlay;
    uint16_t      last_osc;
} debug_state;

typedef struct {
    bool clipboard : 1;
    bool primary   : 1;
} clipboards;

typedef struct {
    str          title;
    str          app_id;
    bool         pointer_changed;
    cursor_shape pointer;
    bool         clipboard_set;
    str          clipboard_text;
    clipboards   clipboard_into;
    bool         notification;
    str          notification_title;
    str          notification_body;
} host_requests;

typedef struct {
    char   text[VT_TEXT_MAX];
    size_t len;
} vt_text;

/* What the program asks of the window. */
typedef struct {
    vt_text      titles[VT_TITLE_STACK_MAX + 1]; /* The one shown is on top. */
    size_t       titles_top;
    bool         title_changed;
    vt_text      app_id;
    bool         app_id_changed;
    cursor_shape pointer;
    bool         pointer_changed;
    str_buf      clip;
    clipboards   clip_into;
    vt_text      notify_title;
    vt_text      notify_body;
    bool         notify_pending;
} outbox;

typedef struct {
    arena     uris_memory;
    arena     map_memory;
    arena     text[2]; /* One of them holds the URIs, until the live ones move to the other. */
    int       text_now;
    str      *uris;    /* Empty if it is free. */
    size_t    uris_len;
    size_t    next;    /* None before it is free. */
    size_t    live;
    hashmap  *map;
    size_t    bytes;
    size_t    limit;
    uint16_t  cooldown;
} hyperlinks;

typedef struct {
    bool           ok;
    uint8_t        which;
    uint16_t       row;
    uint16_t       col;
    uint16_t       cur_col;
    bool           pending;
    bool           wide;
    uint8_t        len;
    uint32_t       base;
    grapheme_props last;
    grapheme_state state;
} vt_join;

typedef enum {
    MOUSE_OFF,
    MOUSE_BTN,
    MOUSE_DRAG,
    MOUSE_ANY,
} vt_mouse;

typedef enum {
    CURSOR_STYLE_BLOCK,
    CURSOR_STYLE_UNDERLINE,
    CURSOR_STYLE_BAR,
} cursor_style;

typedef struct {
    color fg;
    color bg;
    color cursor;
    color table[256];
} color_snap;

typedef struct {
    uint32_t origin_mode           : 1;
    uint32_t auto_wrap             : 1;
    uint32_t insert_mode           : 1;
    uint32_t cursor_visible        : 1;
    uint32_t cursor_blink          : 1;
    uint32_t app_cursor            : 1;
    uint32_t app_keypad            : 1;
    uint32_t mouse_sgr             : 1;
    uint32_t mouse_urxvt           : 1;
    uint32_t mouse_pixels          : 1;
    uint32_t focus_event           : 1;
    uint32_t bracket_paste         : 1;
    uint32_t alt_scroll            : 1;
    uint32_t sync_output           : 1;
    uint32_t osc8                  : 1;
    uint32_t reverse               : 1;
    uint32_t reverse_wrap          : 1;
    uint32_t meta_eight_bit        : 1;
    uint32_t num_lock_modifier     : 1;
    uint32_t meta_esc_prefix       : 1;
    uint32_t sixel_display         : 1;
    uint32_t sixel_private_palette : 1;
    uint32_t sixel_cursor_right    : 1;
    uint32_t grapheme_shaping      : 1;
    uint32_t report_theme          : 1;
    uint32_t visibility_reports    : 1;
    uint32_t size_notifications    : 1;
    uint32_t ime                   : 1;
    uint32_t win32_input           : 1;
} vt_flags;

typedef struct {
    uint32_t top;
    uint32_t left;
    uint32_t bottom;
    uint32_t right;
} vt_rect;

typedef enum {
    PEN_FG,
    PEN_BG,
} pen_target;

typedef struct {
    uint16_t registers;
    uint16_t geo_w;
    uint16_t geo_h;
    bool     has_palette;
    color    palette[256];
} sixel_state;

typedef struct {
    uint16_t cols;
    uint16_t rows;
    uint32_t scrollback;
} vt_params;

typedef struct vt_state {
    uint16_t     cols;
    uint16_t     rows;
    grid         grids[2];
    styles      *styles;
    uint8_t      which;
    vt_flags     flags;
    cursor_style cursor_style;
    vt_mouse     mouse;
    uint8_t      modify_other_keys;
    charsets     charsets;
    uint32_t     last_cp;
    vt_join      join;
    bool         ghost;
    uint32_t     saved_mode[32];
    uint8_t      saved_mode_val[32];
    color_scheme scheme;
    color_scheme orig;
    color        table[256];
    color_snap   color_stack[16];
    uint8_t      color_stack_size;
    uint8_t      color_stack_idx;
    uint16_t     kitty_kbd[8];
    uint8_t      kitty_kbd_idx;
    uint16_t     cell_px_w;
    uint16_t     cell_px_h;
    uint16_t     win_px_w;
    uint16_t     win_px_h;
    bool         visible;
    debug_state  debug;
    bool         has_sel_fg;
    color        sel_fg;
    bool         has_sel_bg;
    color        sel_bg;
    sixel_state  sixel;
    kitty_store  kitty;
    str_buf      reply;
    hyperlinks  *hyperlinks;
    uint32_t     link_id;
    uint64_t     line_dirty[VT_MAX_CELLS / 64]; /* a bit for each row, and for each column below */
    uint64_t     tabs[VT_MAX_CELLS / 64];
    outbox       host;
} vt_state;

static charset VtCharsetOf(uint8_t final);
static void VtCharsetsInit(charsets *c);
static bool VtCharsetsPlain(const charsets *c);
static charset VtCharsetsActive(const charsets *c);
static uint32_t VtCharsetsMap(charsets *c, uint32_t cp);
static str VtCtlStringPayload(str bytes, size_t start);
static str VtCtlStringTerminator(str bytes);
static bool VtDebugOverlayAny(debug_overlay o);
static debug_overlay VtDebugParseOsc(str payload);
static void VtDebugApplyOsc(debug_overlay *o, str payload);
static void VtDebugApplyDec(debug_overlay *o, bool enable);
static cursor_shape VtPointerNamed(str name);
static bool VtClipboardsAny(clipboards c);
static void VtOutboxSetTitle(outbox *o, str title);
static void VtOutboxPushTitle(outbox *o);
static void VtOutboxPopTitle(outbox *o);
static void VtOutboxSetAppId(outbox *o, str id);
static void VtOutboxSetPointer(outbox *o, cursor_shape shape);
static void VtOutboxNotify(outbox *o, str title, str body);
static host_requests VtOutboxTake(outbox *o);
static hyperlinks *VtHyperlinksPlaceInMemory(arena *memory);
static bool VtHyperlinksGet(const hyperlinks *h, uint32_t id, str *out);
static uint32_t VtHyperlinksIntern(hyperlinks *h, str uri, const styles *s, uint32_t keep);
/* All but its images: GraphicsKittyStoreRelease those before memory goes. */
static vt_state *VtPlaceInMemory(vt_params params, arena *memory);
static void VtReset(vt_state *vt);
static void VtApplyScheme(vt_state *vt, const color_scheme *next);
static void VtSetDefaultColor(vt_state *vt, bool fg, color c);
static size_t VtFeed(vt_state *vt, ring_batch *batch);
static void VtFeedText(vt_state *vt, str bytes);
static ring_sink VtSink(vt_state *vt);
static bool VtJoinable(const vt_state *vt);
static grid *VtGrid(vt_state *vt);
static const grid *VtGridConst(const vt_state *vt);
static const cell *VtRowCells(const vt_state *vt, uint16_t row);
static cell VtCell(const vt_state *vt, uint16_t row, uint16_t col);
static void VtViewScroll(vt_state *vt, int32_t delta);
static void VtViewBottom(vt_state *vt);
static cursor VtCursor(const vt_state *vt);
static cursor VtCursorCell(const vt_state *vt);
static bool VtCursorVisible(const vt_state *vt);
static cursor_style VtCursorStyle(const vt_state *vt);
static bool VtAltScreen(const vt_state *vt);
static uint32_t VtScrollOffset(const vt_state *vt);
static void VtDecodeImagesInBackground(vt_state *vt);
static bool VtCollectImages(vt_state *vt);
static void VtPrepareImages(vt_state *vt);
static int64_t VtImageBase(const vt_state *vt);
static void VtResize(vt_state *vt, uint16_t cols, uint16_t rows);
static void VtReportSize(vt_state *vt);
static void VtSetPixelSize(vt_state *vt, uint32_t cell_w, uint32_t cell_h, uint32_t win_w, uint32_t win_h);
static void VtMarkDirty(vt_state *vt, uint16_t row);
static void VtMarkDirtyAll(vt_state *vt);
static void VtClearDirty(vt_state *vt);
static bool VtLineDirty(const vt_state *vt, uint16_t row);
static void VtRespond(vt_state *vt, str bytes);
static void VtRespondFmt(vt_state *vt, const char *fmt, ...);
static str VtTakeReply(vt_state *vt);
static cursor_shape VtPointer(const vt_state *vt);
static host_requests VtTakeHostRequests(vt_state *vt);
static void VtPrintCodepoint(vt_state *vt, uint32_t cp);
static void VtPrintPlain(vt_state *vt, str bytes);
static style VtPenStyle(const vt_state *vt);
static style_id VtPenId(const vt_state *vt);
static style VtStyleOf(const vt_state *vt, cell c);
static void VtCup(vt_state *vt, uint16_t row1, uint16_t col1);
static void VtCuu(vt_state *vt, uint16_t count);
static void VtCud(vt_state *vt, uint16_t count);
static void VtCuf(vt_state *vt, uint16_t count);
static void VtCub(vt_state *vt, uint16_t count);
static void VtSetCol(vt_state *vt, uint16_t col);
static void VtCarriageReturn(vt_state *vt);
static void VtTab(vt_state *vt);
static void VtTabForward(vt_state *vt, uint16_t count);
static void VtTabBack(vt_state *vt, uint16_t count);
static void VtSetTab(vt_state *vt);
static void VtTabClear(vt_state *vt, uint16_t mode);
static void VtBackspace(vt_state *vt);
static void VtGoHome(vt_state *vt);
static void VtIndex(vt_state *vt);
static void VtReverseIndex(vt_state *vt);
static void VtEd(vt_state *vt, uint16_t mode);
static void VtEl(vt_state *vt, uint16_t mode);
static void VtIch(vt_state *vt, uint16_t n);
static void VtDch(vt_state *vt, uint16_t n);
static void VtEch(vt_state *vt, uint16_t n);
static void VtIl(vt_state *vt, uint16_t n);
static void VtDl(vt_state *vt, uint16_t n);
static void VtRep(vt_state *vt, uint16_t n);
static void VtRegionScrollUp(vt_state *vt, uint16_t n);
static void VtRegionScrollDown(vt_state *vt, uint16_t n);
static void VtDecstbm(vt_state *vt, uint16_t top, uint16_t bottom);
static void VtSaveCursor(vt_state *vt);
static void VtRestoreCursor(vt_state *vt);
static void VtReportTheme(vt_state *vt);
static void VtReportVisibility(vt_state *vt);
static void VtSetPenColor(vt_state *vt, pen_target which, const color *c);
static void VtResetPen(vt_state *vt);
static void VtSetFgIndex(vt_state *vt, uint32_t idx);
static color VtColorIndex(const vt_state *vt, uint32_t i);
static void VtSetUnderlineColor(vt_state *vt, color c);
static void VtClearUnderlineColor(vt_state *vt);
static void VtInitTable(vt_state *vt);
static void VtSetIndexColor(vt_state *vt, uint8_t idx, color c);
static void VtResetIndexColor(vt_state *vt, uint8_t idx);
static void VtResetPalette(vt_state *vt);
static void VtXtPushColors(vt_state *vt, uint32_t slot0);
static void VtXtPopColors(vt_state *vt, uint32_t slot0);
static void VtXtReportColors(vt_state *vt);
static void VtSetMode(vt_state *vt, const uint32_t *params, size_t len, bool enable);
static void VtSetPrivate(vt_state *vt, const uint32_t *params, size_t len, bool enable);
static void VtSavePrivate(vt_state *vt, const uint32_t *params, size_t len);
static void VtRestorePrivate(vt_state *vt, const uint32_t *params, size_t len);
static uint16_t VtPrivateMode(const vt_state *vt, uint32_t n);
static uint16_t VtAnsiMode(const vt_state *vt, uint32_t n);
static void VtSetModifyKeys(vt_state *vt, const uint32_t *params, size_t len);
static void VtSetCursorStyle(vt_state *vt, uint32_t n);
static uint16_t VtCursorStyleParam(const vt_state *vt);
static void VtSoftReset(vt_state *vt);
static uint16_t VtCursorReportRow(const vt_state *vt);
static uint16_t VtPixelWidth(const vt_state *vt, bool window);
static uint16_t VtPixelHeight(const vt_state *vt, bool window);
static void VtSetVisible(vt_state *vt, bool on);
static void VtXtsmgraphics(vt_state *vt, uint32_t pi, uint32_t pa, uint32_t pv, uint32_t pv2);
static void VtFeedSixel(vt_state *vt, bool transparent, str body);
static uint16_t VtKittyKeyboard(const vt_state *vt);
static void VtKittyKbdQuery(vt_state *vt);
static void VtKittyKbdPush(vt_state *vt, uint32_t flags);
static void VtKittyKbdPop(vt_state *vt, uint32_t count);
static void VtKittyKbdSet(vt_state *vt, uint32_t flags, uint32_t mode);
static void VtDecaln(vt_state *vt);
static void VtDeccara(vt_state *vt, vt_rect rect, const uint32_t *attrs, size_t len);
static void VtDecrara(vt_state *vt, vt_rect rect, const uint32_t *attrs, size_t len);
static void VtDeccra(vt_state *vt, vt_rect rect, uint32_t dst_top_rel, uint32_t dst_left_col);
static void VtDecfra(vt_state *vt, uint32_t ch, vt_rect rect);
static void VtDecera(vt_state *vt, vt_rect rect);
static void VtC0Dispatch(vt_state *vt, uint8_t byte);
static void VtEscDispatch(vt_state *vt, str bytes);
static void VtDcsDispatch(vt_state *vt, str bytes);
static void VtOscDispatch(vt_state *vt, str bytes);
