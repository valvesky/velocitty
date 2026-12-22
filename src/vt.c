#include "vt.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define VT_UTF8_CHUNK         256
#define VT_TITLE_STACK_MAX    128
#define VT_HYPERLINK_COOLDOWN 256
#define VT_REPLY_FMT_MAX      96
#define VT_FLAG(field)                                                                                                 \
    do {                                                                                                               \
        int old = f->field;                                                                                            \
        if (set >= 0) {                                                                                                \
            f->field = (uint32_t)set;                                                                                  \
        }                                                                                                              \
        return old;                                                                                                    \
    } while (0)

typedef struct {
    ring_batch *batch;
    run         run;
} vt_donated;

typedef struct {
    uint64_t     *used;
    size_t        bits;
    const styles *styles;
} vt_link_mark;

typedef struct {
    color_scheme prev;
    color_scheme next;
} vt_remap;

typedef struct {
    bool  fg;
    color c;
} vt_set_default;

typedef enum {
    VT_DYN_FG     = 10,
    VT_DYN_BG     = 11,
    VT_DYN_CURSOR = 12,
    VT_DYN_SEL_BG = 17,
    VT_DYN_SEL_FG = 19,
} vt_dynamic;

typedef struct {
    const char *name;
    const char *value;
} vt_cap;

static const vt_cap vt_caps[] = {
    { "TN", IDENTITY_TERM },   { "name", IDENTITY_TERM }, { "Co", "256" },         { "colors", "256" },
    { "RGB", "8" },            { "Tc", "" },              { "bce", "" },           { "kmous", "\x1b[<" },
    { "sitm", "\x1b[3m" },     { "ritm", "\x1b[23m" },    { "smul", "\x1b[4m" },   { "rmul", "\x1b[24m" },
};

static inline uint16_t
VtSatAdd16(uint32_t a, uint32_t b)
{
    return a + b > UINT16_MAX ? UINT16_MAX : (uint16_t)(a + b);
}

static inline uint16_t
VtSatSub16(uint16_t a, uint16_t b)
{
    return a > b ? (uint16_t)(a - b) : 0;
}

static inline uint16_t
VtSatMul16(uint32_t a, uint32_t b)
{
    return a * b > UINT16_MAX ? UINT16_MAX : (uint16_t)(a * b);
}

static inline __attribute__((always_inline)) bool
VtColorEqual(color a, color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static bool
VtUtf8Valid(str s)
{
    for (size_t i = 0; i < s.len;) {
        uint8_t b = (uint8_t)s.ptr[i];
        size_t len;
        uint32_t cp;

        if (b < 0x80) {
            i++;
            continue;
        }
        len = b >= 0xF0 && b <= 0xF7 ? 4 : b >= 0xE0 && b <= 0xEF ? 3 : b >= 0xC0 && b <= 0xDF ? 2 : 0;
        if (!len || i + len > s.len || !SimdUtf8DecodeSeq((str){ s.ptr + i, len }, &cp)) {
            return false;
        }
        i += len;
    }
    return true;
}

static charset
VtCharsetOf(uint8_t final)
{
    return final == '0' ? CHARSET_DEC_SPECIAL : CHARSET_ASCII;
}

static void
VtCharsetsInit(charsets *c)
{
    *c = (charsets){ .single = -1 };
}

static bool
VtCharsetsPlain(const charsets *c)
{
    return c->single < 0 && c->g[c->gl] == CHARSET_ASCII;
}

static charset
VtCharsetsActive(const charsets *c)
{
    return c->g[c->gl];
}

static uint32_t
VtCharsetsMapDec(uint32_t cp)
{
    switch (cp) {
    case '`': return 0x25C6;
    case 'a': return 0x2592;
    case 'f': return 0x00B0;
    case 'g': return 0x00B1;
    case 'j': return 0x2518;
    case 'k': return 0x2510;
    case 'l': return 0x250C;
    case 'm': return 0x2514;
    case 'n': return 0x253C;
    case 'o': return 0x23BA;
    case 'p': return 0x23BB;
    case 'q': return 0x2500;
    case 'r': return 0x23BC;
    case 's': return 0x23BD;
    case 't': return 0x251C;
    case 'u': return 0x2524;
    case 'v': return 0x2534;
    case 'w': return 0x252C;
    case 'x': return 0x2502;
    case 'y': return 0x2264;
    case 'z': return 0x2265;
    case '{': return 0x03C0;
    case '|': return 0x2260;
    case '}': return 0x00A3;
    case '~': return 0x00B7;
    case '_': return 0x00A0;
    default: return cp;
    }
}

static uint32_t
VtCharsetsMap(charsets *c, uint32_t cp)
{
    uint8_t idx;

    if (cp < 0x20 || cp > 0x7E) {
        return cp;
    }
    idx = c->single >= 0 ? (uint8_t)c->single : c->gl;
    c->single = -1;
    return c->g[idx] == CHARSET_DEC_SPECIAL ? VtCharsetsMapDec(cp) : cp;
}

static str
VtCtlStringPayload(str bytes, size_t start)
{
    size_t end = bytes.len;

    if (end > 0 && bytes.ptr[end - 1] == 0x07) {
        end--;
    } else if (end >= 2 && bytes.ptr[end - 2] == 0x1b && bytes.ptr[end - 1] == '\\') {
        end -= 2;
    }
    if (start >= end) {
        return (str){ "", 0 };
    }
    return (str){ bytes.ptr + start, end - start };
}

static str
VtCtlStringTerminator(str bytes)
{
    if (bytes.len > 0 && bytes.ptr[bytes.len - 1] == 0x07) {
        return STR("\x07");
    }
    return STR("\x1b\\");
}

static bool
VtDebugOverlayAny(debug_overlay o)
{
    return o.grid || o.wrap || o.lcf || o.cursor || o.dirty || o.region || o.wide || o.hud;
}

static debug_overlay
VtDebugAll(void)
{
    return (debug_overlay){ 1, 1, 1, 1, 1, 1, 1, 1 };
}

static debug_overlay
VtDebugParseOsc(str payload)
{
    str s = StrTrim(payload);
    debug_overlay out = { 0 };

    if (!s.len || StrEqNoCase(s, STR("on")) || StrEqNoCase(s, STR("all")) || StrEq(s, STR("1"))) {
        return VtDebugAll();
    }
    if (StrEqNoCase(s, STR("off")) || StrEq(s, STR("0"))) {
        return out;
    }
    for (size_t i = 0; i < s.len;) {
        size_t j;
        str tok;

        while (i < s.len && strchr(",; \t", s.ptr[i])) {
            i++;
        }
        j = i;
        while (j < s.len && !strchr(",; \t", s.ptr[j])) {
            j++;
        }
        if (j == i) {
            break;
        }
        tok = (str){ s.ptr + i, j - i };
        i = j;
        if (StrEqNoCase(tok, STR("grid"))) {
            out.grid = true;
        } else if (StrEqNoCase(tok, STR("wrap"))) {
            out.wrap = true;
        } else if (StrEqNoCase(tok, STR("lcf"))) {
            out.lcf = true;
        } else if (StrEqNoCase(tok, STR("cursor"))) {
            out.cursor = true;
        } else if (StrEqNoCase(tok, STR("dirty"))) {
            out.dirty = true;
        } else if (StrEqNoCase(tok, STR("region"))) {
            out.region = true;
        } else if (StrEqNoCase(tok, STR("wide"))) {
            out.wide = true;
        } else if (StrEqNoCase(tok, STR("hud"))) {
            out.hud = true;
        } else if (StrEqNoCase(tok, STR("all")) || StrEqNoCase(tok, STR("on"))) {
            return VtDebugAll();
        } else if (StrEqNoCase(tok, STR("off"))) {
            return (debug_overlay){ 0 };
        }
    }
    return out;
}

static void
VtDebugApplyOsc(debug_overlay *o, str payload)
{
    *o = DEBUG_LIVE ? VtDebugParseOsc(payload) : (debug_overlay){ 0 };
}

static void
VtDebugApplyDec(debug_overlay *o, bool enable)
{
    *o = DEBUG_LIVE && enable ? VtDebugAll() : (debug_overlay){ 0 };
}

static cursor_shape
VtPointerNamed(str name)
{
    static const struct {
        cursor_shape shape;
        const char  *names[4];
    } table[] = {
        { CURSOR_SHAPE_DEFAULT, { "default", "arrow", "left_ptr" } },
        { CURSOR_SHAPE_TEXT, { "text", "xterm", "ibeam", "IBeam" } },
        { CURSOR_SHAPE_HAND, { "pointer", "hand", "hand2", "pointing_hand" } },
        { CURSOR_SHAPE_WAIT, { "wait", "watch", "progress" } },
        { CURSOR_SHAPE_CROSSHAIR, { "crosshair", "cross" } },
        { CURSOR_SHAPE_NOT_ALLOWED, { "not-allowed", "pirate", "X_cursor" } },
        { CURSOR_SHAPE_HELP, { "help", "question_arrow" } },
    };

    for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
        for (size_t k = 0; k < 4 && table[i].names[k]; k++) {
            if (StrEq(name, StrCstr(table[i].names[k]))) {
                return table[i].shape;
            }
        }
    }
    return CURSOR_SHAPE_DEFAULT;
}

static bool
VtClipboardsAny(clipboards c)
{
    return c.clipboard || c.primary;
}

static void
VtOutboxFree(outbox *o)
{
    StrBufFree(&o->title);
    for (size_t i = 0; i < o->title_stack_len; i++) {
        StrBufFree(&o->title_stack[i]);
    }
    free(o->title_stack);
    StrBufFree(&o->app_id);
    StrBufFree(&o->clip);
    StrBufFree(&o->notify_title);
    StrBufFree(&o->notify_body);
    *o = (outbox){ 0 };
}

static void
VtOutboxSetTitle(outbox *o, str title)
{
    o->title_changed = StrBufSet(&o->title, title);
}

static void
VtOutboxPushTitle(outbox *o)
{
    str_buf copy = { 0 };

    if (o->title_stack_len >= VT_TITLE_STACK_MAX) {
        return;
    }
    if (o->title_stack_len == o->title_stack_cap) {
        size_t cap = o->title_stack_cap ? o->title_stack_cap * 2 : 8;
        str_buf *p = realloc(o->title_stack, cap * sizeof *p);

        if (!p) {
            return;
        }
        o->title_stack = p;
        o->title_stack_cap = cap;
    }
    if (o->title.len && !StrBufSet(&copy, StrBufView(&o->title))) {
        return;
    }
    o->title_stack[o->title_stack_len++] = copy;
}

static void
VtOutboxPopTitle(outbox *o)
{
    if (!o->title_stack_len) {
        return;
    }
    StrBufFree(&o->title);
    o->title = o->title_stack[--o->title_stack_len];
    o->title_changed = true;
}

static void
VtOutboxSetAppId(outbox *o, str id)
{
    o->app_id_changed = StrBufSet(&o->app_id, id);
}

static void
VtOutboxSetPointer(outbox *o, cursor_shape shape)
{
    o->pointer = shape;
    o->pointer_changed = true;
}

static void
VtOutboxSetClipboard(outbox *o, char *owned, size_t len, clipboards into)
{
    o->clip_into = StrBufAdopt(&o->clip, owned, len) ? into : (clipboards){ 0 };
}

static void
VtOutboxNotify(outbox *o, str title, str body)
{
    o->notify_pending = StrBufSet(&o->notify_title, title) && StrBufSet(&o->notify_body, body);
}

static host_requests
VtOutboxTake(outbox *o)
{
    host_requests r = { 0 };

    if (o->title_changed) {
        r.title = StrBufView(&o->title);
    }
    if (o->app_id_changed) {
        r.app_id = StrBufView(&o->app_id);
    }
    if (o->pointer_changed) {
        r.pointer_changed = true;
        r.pointer = o->pointer;
    }
    if (VtClipboardsAny(o->clip_into)) {
        r.clipboard_set = true;
        r.clipboard_text = StrBufView(&o->clip);
        r.clipboard_into = o->clip_into;
    }
    if (o->notify_pending) {
        r.notification = true;
        r.notification_title = StrBufView(&o->notify_title);
        r.notification_body = StrBufView(&o->notify_body);
    }
    o->title_changed = false;
    o->app_id_changed = false;
    o->pointer_changed = false;
    o->clip_into = (clipboards){ 0 };
    o->notify_pending = false;
    return r;
}

static void
VtHyperlinksFree(hyperlinks *h)
{
    for (size_t i = 0; i < h->uris_len; i++) {
        free((void *)h->uris[i].ptr);
    }
    free(h->uris);
    free(h->map);
    free(h->free_ids);
    *h = (hyperlinks){ .limit = HYPERLINKS_MIN_ENTRIES };
}

static bool
VtHyperlinksGet(const hyperlinks *h, uint32_t id, str *out)
{
    if (id == 0 || id > h->uris_len || !h->uris[id - 1].len) {
        return false;
    }
    *out = h->uris[id - 1];
    return true;
}

static size_t
VtHyperlinksLive(const hyperlinks *h)
{
    return h->uris_len - h->free_len;
}

static bool
VtHyperlinksFull(const hyperlinks *h, size_t len)
{
    return VtHyperlinksLive(h) >= h->limit || h->bytes + len > HYPERLINKS_MAX_BYTES;
}

static uint32_t
VtHyperlinksFind(const hyperlinks *h, str uri)
{
    uint32_t mask = h->map_cap - 1;

    if (!h->map_cap) {
        return 0;
    }
    for (uint32_t i = (uint32_t)StrHash(uri) & mask;; i = (i + 1) & mask) {
        uint32_t id = h->map[i];
        str u;

        if (!id) {
            return 0;
        }
        u = h->uris[id - 1];
        if (u.len == uri.len && !memcmp(u.ptr, uri.ptr, uri.len)) {
            return id;
        }
    }
}

static void
VtHyperlinksPlace(uint32_t *map, uint32_t cap, str uri, uint32_t id)
{
    uint32_t mask = cap - 1;
    uint32_t i = (uint32_t)StrHash(uri) & mask;

    while (map[i]) {
        i = (i + 1) & mask;
    }
    map[i] = id;
}

static bool
VtHyperlinksRebuild(hyperlinks *h, uint32_t cap)
{
    uint32_t *map = calloc(cap, sizeof *map);

    if (!map) {
        return false;
    }
    for (size_t i = 0; i < h->uris_len; i++) {
        if (h->uris[i].len) {
            VtHyperlinksPlace(map, cap, h->uris[i], (uint32_t)i + 1);
        }
    }
    free(h->map);
    h->map = map;
    h->map_cap = cap;
    return true;
}

static void
VtHyperlinksMark(void *ctx, cell c)
{
    vt_link_mark *m = ctx;
    uint32_t id;

    if (c.style >= m->styles->list_len) {
        return;
    }
    id = GridStyleLinkId(m->styles->list[c.style]);
    if (id && id < m->bits) {
        m->used[id / 64] |= 1ull << (id % 64);
    }
}

static void
VtHyperlinksCollect(hyperlinks *h, const styles *s, uint32_t keep)
{
    size_t n = h->uris_len;
    vt_link_mark m = { calloc((n + 1 + 63) / 64, sizeof(uint64_t)), n + 1, s };
    size_t k = keep < n ? keep : n;
    bool removed = false;

    if (!m.used) {
        return;
    }
    m.used[k / 64] |= 1ull << (k % 64);
    GridStylesForEachCell(s, &m, VtHyperlinksMark);
    for (size_t id = 1; id <= n; id++) {
        str *u = &h->uris[id - 1];

        if (!u->len || (m.used[id / 64] >> (id % 64) & 1)) {
            continue;
        }
        if (h->free_len == h->free_cap) {
            size_t cap = h->free_cap ? h->free_cap * 2 : 64;
            uint32_t *p = realloc(h->free_ids, cap * sizeof *p);

            if (!p) {
                break;
            }
            h->free_ids = p;
            h->free_cap = cap;
        }
        h->free_ids[h->free_len++] = (uint32_t)id;
        h->bytes -= u->len;
        free((void *)u->ptr);
        *u = (str){ NULL, 0 };
        removed = true;
    }
    if (removed) {
        memset(h->map, 0, h->map_cap * sizeof *h->map);
        for (size_t i = 0; i < h->uris_len; i++) {
            if (h->uris[i].len) {
                VtHyperlinksPlace(h->map, h->map_cap, h->uris[i], (uint32_t)i + 1);
            }
        }
    }
    free(m.used);
}

static uint32_t
VtHyperlinksIntern(hyperlinks *h, str uri, const styles *s, uint32_t keep)
{
    uint32_t id;
    char *owned;
    bool reuse;

    if (!uri.len || uri.len > HYPERLINKS_MAX_URI) {
        return 0;
    }
    for (size_t i = 0; i < uri.len; i++) {
        uint8_t b = (uint8_t)uri.ptr[i];

        if (b < 0x20 || b == 0x7F) {
            return 0;
        }
    }
    id = VtHyperlinksFind(h, uri);
    if (id) {
        return id;
    }
    if (VtHyperlinksFull(h, uri.len)) {
        if (h->cooldown) {
            h->cooldown--;
            return 0;
        }
        VtHyperlinksCollect(h, s, keep);
        h->limit = (size_t)GridGrownLimit((uint32_t)h->limit, (uint32_t)VtHyperlinksLive(h), HYPERLINKS_MAX_ENTRIES);
        if (VtHyperlinksFull(h, uri.len)) {
            h->cooldown = VT_HYPERLINK_COOLDOWN;
            return 0;
        }
    }
    if ((VtHyperlinksLive(h) + 1) * 2 > h->map_cap) {
        uint32_t cap = h->map_cap ? h->map_cap * 2 : 64;

        if (!VtHyperlinksRebuild(h, cap)) {
            return 0;
        }
    }
    owned = malloc(uri.len);
    if (!owned) {
        return 0;
    }
    memcpy(owned, uri.ptr, uri.len);
    reuse = h->free_len != 0;
    if (reuse) {
        id = h->free_ids[h->free_len - 1];
    } else {
        if (h->uris_len == h->uris_cap) {
            size_t cap = h->uris_cap ? h->uris_cap * 2 : 64;
            str *p = realloc(h->uris, cap * sizeof *p);

            if (!p) {
                free(owned);
                return 0;
            }
            h->uris = p;
            h->uris_cap = cap;
        }
        h->uris[h->uris_len++] = (str){ NULL, 0 };
        id = (uint32_t)h->uris_len;
    }
    if (reuse) {
        h->free_len--;
    }
    h->uris[id - 1] = (str){ owned, uri.len };
    VtHyperlinksPlace(h->map, h->map_cap, h->uris[id - 1], id);
    h->bytes += uri.len;
    return id;
}

static inline __attribute__((always_inline)) grid *
VtGrid(vt_state *vt)
{
    return &vt->grids[vt->which];
}

static inline __attribute__((always_inline)) const grid *
VtGridConst(const vt_state *vt)
{
    return &vt->grids[vt->which];
}

static inline __attribute__((always_inline)) void
VtMarkDirty(vt_state *vt, uint16_t row)
{
    if (row < vt->rows) {
        vt->line_dirty[row / 64] |= 1ull << (row % 64);
    }
}

static void
VtMarkDirtyAll(vt_state *vt)
{
    memset(vt->line_dirty, 0xFF, vt->line_dirty_len * sizeof *vt->line_dirty);
}

static void
VtClearDirty(vt_state *vt)
{
    memset(vt->line_dirty, 0, vt->line_dirty_len * sizeof *vt->line_dirty);
}

static bool
VtLineDirty(const vt_state *vt, uint16_t row)
{
    if (row >= vt->rows) {
        return false;
    }
    return (vt->line_dirty[row / 64] >> (row % 64)) & 1;
}

static void
VtRespond(vt_state *vt, str bytes)
{
    StrBufAppend(&vt->reply, bytes);
}

static void
VtRespondFmt(vt_state *vt, const char *fmt, ...)
{
    size_t start = vt->reply.len;
    va_list ap;
    bool ok;

    va_start(ap, fmt);
    ok = StrBufAppendFmtV(&vt->reply, fmt, ap);
    va_end(ap);
    if (!ok || vt->reply.len - start >= VT_REPLY_FMT_MAX) {
        vt->reply.len = start;
    }
}

static str
VtTakeReply(vt_state *vt)
{
    str r = StrBufView(&vt->reply);

    vt->reply.len = 0;
    return r;
}

static void
VtDefaultTabs(uint64_t *tabs, size_t len, uint16_t cols)
{
    memset(tabs, 0, len * sizeof *tabs);
    for (uint32_t c = 8; c < cols; c += 8) {
        tabs[c / 64] |= 1ull << (c % 64);
    }
}

static bool
VtTabIsSet(const vt_state *vt, uint16_t col)
{
    size_t i = col / 64;

    return i < vt->tabs_len && (vt->tabs[i] >> (col % 64) & 1);
}

static color
VtColorIndex(const vt_state *vt, uint32_t i)
{
    return vt->table[i < 255 ? i : 255];
}

static void
VtInitTable(vt_state *vt)
{
    for (int i = 0; i < 256; i++) {
        vt->table[i] = GridColorSchemeColor(&vt->scheme, (uint8_t)i);
    }
}

static void
VtResetFields(vt_state *vt)
{
    vt->which = 0;
    vt->flags = (vt_flags){
        .auto_wrap = true,
        .cursor_visible = true,
        .reverse_wrap = true,
        .meta_eight_bit = true,
        .num_lock_modifier = true,
        .meta_esc_prefix = true,
        .sixel_private_palette = true,
        .win32_input = vt->flags.win32_input,
    };
    vt->link_id = 0;
    vt->cursor_style = CURSOR_STYLE_BLOCK;
    vt->mouse = MOUSE_OFF;
    vt->modify_other_keys = VT_DEFAULT_MODIFY_OTHER_KEYS;
    VtCharsetsInit(&vt->charsets);
    vt->last_cp = ' ';
    vt->join = (vt_join){ .len = 1, .base = ' ', .last = { .width = 1, .klass = GRAPHEME_OTHER } };
    memset(vt->saved_mode, 0, sizeof vt->saved_mode);
    memset(vt->saved_mode_val, 0, sizeof vt->saved_mode_val);
    vt->debug = (debug_state){ 0 };
    vt->has_sel_fg = false;
    vt->has_sel_bg = false;
    vt->sixel = (sixel_state){ .registers = 256 };
    vt->color_stack_size = 0;
    vt->color_stack_idx = 0;
    memset(vt->kitty_kbd, 0, sizeof vt->kitty_kbd);
    vt->kitty_kbd_idx = 0;
}

static int
VtInit(vt_state *vt, uint16_t cols, uint16_t rows, uint32_t scrollback)
{
    memset(vt, 0, sizeof *vt);
    vt->cols = cols;
    vt->rows = rows;
    vt->styles = GridStylesCreate();
    if (!vt->styles) {
        return -1;
    }
    if (GridInit(&vt->grids[0], cols, rows, scrollback > rows ? scrollback : rows, vt->styles, 0)) {
        goto fail_styles;
    }
    if (GridInit(&vt->grids[1], cols, rows, rows, vt->styles, 1)) {
        goto fail_primary;
    }
    vt->line_dirty_len = ((size_t)rows + 63) / 64;
    vt->line_dirty = malloc(vt->line_dirty_len * sizeof *vt->line_dirty);
    if (!vt->line_dirty) {
        goto fail_alt;
    }
    VtMarkDirtyAll(vt);
    vt->tabs_len = ((size_t)cols + 63) / 64;
    vt->tabs = malloc(vt->tabs_len * sizeof *vt->tabs);
    if (!vt->tabs) {
        goto fail_dirty;
    }
    VtDefaultTabs(vt->tabs, vt->tabs_len, cols);
    GridColorSchemeDefault(&vt->scheme);
    vt->orig = vt->scheme;
    vt->cell_px_w = 8;
    vt->cell_px_h = 16;
    vt->visible = true;
    vt->hyperlinks.limit = HYPERLINKS_MIN_ENTRIES;
    VtResetFields(vt);
    VtInitTable(vt);
    GraphicsKittyStoreInit(&vt->kitty);
    GraphicsKittyStoreSetCellSize(&vt->kitty, vt->cell_px_w, vt->cell_px_h);
    return 0;
fail_dirty:
    free(vt->line_dirty);
fail_alt:
    GridFree(&vt->grids[1]);
fail_primary:
    GridFree(&vt->grids[0]);
fail_styles:
    GridStylesDestroy(vt->styles);
    return -1;
}

static void
VtFree(vt_state *vt)
{
    StrBufFree(&vt->reply);
    VtHyperlinksFree(&vt->hyperlinks);
    VtOutboxFree(&vt->host);
    GridFree(&vt->grids[0]);
    GridFree(&vt->grids[1]);
    GridStylesDestroy(vt->styles);
    free(vt->line_dirty);
    free(vt->tabs);
    GraphicsKittyStoreFree(&vt->kitty);
    memset(vt, 0, sizeof *vt);
}

static void
VtReset(vt_state *vt)
{
    VtResetFields(vt);
    if (vt->host.pointer != CURSOR_SHAPE_DEFAULT) {
        VtOutboxSetPointer(&vt->host, CURSOR_SHAPE_DEFAULT);
    }
    vt->scheme = vt->orig;
    VtInitTable(vt);
    GraphicsKittyStoreClear(&vt->kitty);
    VtDefaultTabs(vt->tabs, vt->tabs_len, vt->cols);
    GridReset(&vt->grids[0], &vt->scheme);
    GridReset(&vt->grids[1], &vt->scheme);
    VtMarkDirtyAll(vt);
}

static color
VtRemapColor(color c, const color_scheme *prev, const color_scheme *next)
{
    if (VtColorEqual(c, prev->fg)) {
        return next->fg;
    }
    if (VtColorEqual(c, prev->bg)) {
        return next->bg;
    }
    if (VtColorEqual(c, prev->cursor)) {
        return next->cursor;
    }
    for (int i = 0; i < 16; i++) {
        if (VtColorEqual(c, prev->palette[i])) {
            return next->palette[i];
        }
    }
    return c;
}

static void
VtRemapStyle(void *ctx, style *st)
{
    const vt_remap *r = ctx;

    st->fg = VtRemapColor(st->fg, &r->prev, &r->next);
    st->bg = VtRemapColor(st->bg, &r->prev, &r->next);
}

static void
VtRemapPen(grid *g, const color_scheme *prev, const color_scheme *next)
{
    g->pen.fg = VtRemapColor(g->pen.fg, prev, next);
    g->pen.bg = VtRemapColor(g->pen.bg, prev, next);
    g->saved.pen.fg = VtRemapColor(g->saved.pen.fg, prev, next);
    g->saved.pen.bg = VtRemapColor(g->saved.pen.bg, prev, next);
}

static void
VtReportTheme(vt_state *vt)
{
    VtRespond(vt, GridColorSchemeDark(&vt->scheme) ? STR("\x1b[?997;1n") : STR("\x1b[?997;2n"));
}

static void
VtReportVisibility(vt_state *vt)
{
    VtRespond(vt, vt->visible ? STR("\x1b[?999;1n") : STR("\x1b[?999;2n"));
}

static void
VtApplyScheme(vt_state *vt, const color_scheme *next)
{
    vt_remap remap = { vt->scheme, *next };

    vt->scheme = *next;
    vt->orig = *next;
    VtInitTable(vt);
    GridStylesRecolor(vt->styles, &remap, VtRemapStyle);
    VtRemapPen(&vt->grids[0], &remap.prev, &remap.next);
    VtRemapPen(&vt->grids[1], &remap.prev, &remap.next);
    if (vt->flags.report_theme) {
        VtReportTheme(vt);
    }
    VtMarkDirtyAll(vt);
}

static void
VtSetDefaultStyle(void *ctx, style *st)
{
    const vt_set_default *d = ctx;

    if (d->fg) {
        if (!(st->attrs & ATTR_FG_EXPLICIT)) {
            st->fg = d->c;
        }
    } else if (!(st->attrs & ATTR_BG_EXPLICIT)) {
        st->bg = d->c;
    }
}

static void
VtSetDefaultColor(vt_state *vt, bool fg, color c)
{
    vt_set_default d = { fg, c };

    if (fg) {
        vt->scheme.fg = c;
    } else {
        vt->scheme.bg = c;
    }
    GridStylesRecolor(vt->styles, &d, VtSetDefaultStyle);
    for (int i = 0; i < 2; i++) {
        grid *g = &vt->grids[i];

        if (fg) {
            if (!(g->pen.attrs & ATTR_FG_EXPLICIT)) {
                g->pen.fg = c;
            }
            if (!(g->saved.pen.attrs & ATTR_FG_EXPLICIT)) {
                g->saved.pen.fg = c;
            }
        } else {
            if (!(g->pen.attrs & ATTR_BG_EXPLICIT)) {
                g->pen.bg = c;
            }
            if (!(g->saved.pen.attrs & ATTR_BG_EXPLICIT)) {
                g->saved.pen.bg = c;
            }
        }
    }
    VtMarkDirtyAll(vt);
}

static inline __attribute__((always_inline)) grapheme_props
VtJoinLastProps(const vt_join *j)
{
    return j->len == 1 ? UnicodeGraphemeProps(j->base) : j->last;
}

static inline __attribute__((always_inline)) grapheme_state
VtJoinBreakState(const vt_join *j)
{
    return j->len == 1 ? UnicodeGraphemeStart((grapheme_class)UnicodeGraphemeProps(j->base).klass) : j->state;
}

static inline __attribute__((always_inline)) bool
VtJoinable(const vt_state *vt)
{
    const vt_join *j = &vt->join;
    const grid *g = VtGridConst(vt);

    return j->ok && j->which == vt->which && g->cursor.row == j->row && g->cursor.col == j->cur_col &&
           g->wrap_pending == j->pending;
}

static inline __attribute__((always_inline)) void
VtStartJoin(vt_state *vt, uint16_t row, uint16_t col, uint16_t cur_col, bool pending, bool wide, uint32_t cp)
{
    vt->join = (vt_join){
        .ok = true,
        .which = vt->which,
        .row = row,
        .col = col,
        .cur_col = cur_col,
        .pending = pending,
        .wide = wide,
        .len = 1,
        .base = cp,
        .last = { .width = 1, .klass = GRAPHEME_OTHER },
    };
}

static inline __attribute__((always_inline)) bool
VtPrintsPlain(const vt_state *vt)
{
    return !vt->flags.insert_mode && VtCharsetsPlain(&vt->charsets);
}

static style
VtPenStyle(const vt_state *vt)
{
    const grid *g = VtGridConst(vt);
    style st = { .fg = g->pen.fg, .bg = g->pen.bg, .ul = g->pen.ul, .attrs = g->pen.attrs };

    st.attrs = (attrs)((st.attrs & ~ATTR_LINK) | (vt->flags.osc8 ? ATTR_LINK : 0));
    GridStyleSetImage(&st, vt->flags.osc8 ? vt->link_id : 0);
    return st;
}

static inline __attribute__((always_inline)) style_id
VtPenId(const vt_state *vt)
{
    return GridStylesIntern(vt->styles, VtPenStyle(vt));
}

static inline __attribute__((always_inline)) style
VtStyleOf(const vt_state *vt, cell c)
{
    return GridStylesOf(vt->styles, c);
}

static inline __attribute__((always_inline)) void
VtFlushRow(vt_state *vt, uint16_t end)
{
    grid *g;

    if (!end) {
        return;
    }
    g = VtGrid(vt);
    GridNoteWrite(g, g->cursor.row, end);
    VtMarkDirty(vt, g->cursor.row);
}

static uint32_t
VtPlaceholderId(const vt_state *vt)
{
    const pen *p = &VtGridConst(vt)->pen;

    if (p->fg_index >= 0) {
        return (uint32_t)p->fg_index;
    }
    return (uint32_t)p->fg.r << 16 | (uint32_t)p->fg.g << 8 | p->fg.b;
}

static void
VtStampPlaceholder(vt_state *vt, cell *slot)
{
    style st = GridStylesOf(vt->styles, *slot);
    uint32_t id = VtPlaceholderId(vt);

    if (GridStyleImage(st) == id && !(st.attrs & ATTR_LINK)) {
        return;
    }
    GridStyleSetImage(&st, id);
    st.attrs &= (attrs)~ATTR_LINK;
    slot->style = GridStylesIntern(vt->styles, st);
}

static void
VtSetFgIndex(vt_state *vt, uint32_t idx)
{
    grid *g = VtGrid(vt);

    g->pen.fg = VtColorIndex(vt, idx);
    g->pen.attrs |= ATTR_FG_EXPLICIT;
    g->pen.fg_index = (int16_t)(idx < 255 ? idx : 255);
}

static void
VtJoinMarks(vt_state *vt, const uint32_t *marks, size_t count)
{
    vt_join *j = &vt->join;
    grid *g;
    cell *slot;
    uint32_t buf[CLUSTERS_MAX_LEN];
    size_t n = 0;
    uint8_t len0;
    uint32_t kept = 0;

    if (!VtJoinable(vt)) {
        return;
    }
    g = VtGrid(vt);
    slot = GridCellPtr(g, j->row, j->col);
    if (!vt->ghost) {
        uint32_t one;
        size_t len;
        const uint32_t *cur = GridStylesText(vt->styles, *slot, &one, &len);

        n = len < CLUSTERS_MAX_LEN ? len : CLUSTERS_MAX_LEN;
        memcpy(buf, cur, n * sizeof *buf);
    }
    len0 = j->len;
    for (size_t i = 0; i < count; i++) {
        uint32_t cp = marks[i];

        if ((cp == 0xFE0E || cp == 0xFE0F) && UnicodeGraphemeProps(j->base).klass != GRAPHEME_EXT_PICT) {
            continue;
        }
        if (j->len >= CLUSTERS_MAX_LEN) {
            break;
        }
        j->len++;
        kept = cp;
        if (!vt->ghost && n < CLUSTERS_MAX_LEN) {
            buf[n++] = cp;
        }
    }
    if (j->len == len0) {
        return;
    }
    j->last = UnicodeGraphemeProps(kept);
    j->state = (grapheme_state){ 0 };
    if (vt->ghost) {
        return;
    }
    slot->codepoint = GridStylesInternCluster(vt->styles, buf, n);
    if (j->base == KITTY_PLACEHOLDER) {
        VtStampPlaceholder(vt, slot);
    }
    GridNoteWrite(g, j->row, (uint16_t)(j->col + 1));
    VtMarkDirty(vt, j->row);
}

static void VtIndex(vt_state *vt);

static void
VtDoWrap(vt_state *vt)
{
    grid *g = VtGrid(vt);

    g->wrap_pending = false;
    GridSetRowWrap(g, g->cursor.row, true);
    g->cursor.col = 0;
    VtIndex(vt);
}

static void
VtWidenJoin(vt_state *vt)
{
    vt_join *j = &vt->join;
    grid *g = VtGrid(vt);
    uint16_t end;

    if (j->col + 1 >= vt->cols) {
        if (!vt->ghost) {
            style_id id = VtPenId(vt);
            cell *slot = GridCellPtr(g, j->row, j->col);
            cell moved = *slot;
            cell *row;

            *slot = (cell){ ' ', id };
            g->cursor.col = j->col;
            g->wrap_pending = false;
            VtDoWrap(vt);
            g = VtGrid(vt);
            row = GridCellPtr(g, g->cursor.row, 0);
            row[0] = moved;
            row[1] = (cell){ 0, moved.style };
            GridNoteWrite(g, g->cursor.row, 2);
            VtMarkDirty(vt, g->cursor.row);
        } else {
            g->cursor.col = j->col;
            g->wrap_pending = false;
            VtDoWrap(vt);
            g = VtGrid(vt);
        }
        j->row = g->cursor.row;
        j->col = 0;
    } else if (!vt->ghost) {
        cell *row = GridCellPtr(g, j->row, 0);

        row[j->col + 1] = (cell){ 0, row[j->col].style };
        GridNoteWrite(g, j->row, (uint16_t)(j->col + 2));
        VtMarkDirty(vt, j->row);
    }
    end = (uint16_t)(j->col + 2);
    if (end >= vt->cols) {
        g->cursor.col = (uint16_t)(vt->cols - 1);
        g->wrap_pending = vt->flags.auto_wrap;
    } else {
        g->cursor.col = end;
        g->wrap_pending = false;
    }
    j->ok = true;
    j->wide = true;
    j->cur_col = g->cursor.col;
    j->pending = g->wrap_pending;
}

static void
VtNarrowJoin(vt_state *vt)
{
    vt_join *j = &vt->join;
    grid *g = VtGrid(vt);

    if (!vt->ghost && j->col + 1 < vt->cols) {
        cell *row = GridCellPtr(g, j->row, 0);

        row[j->col + 1] = (cell){ ' ', row[j->col].style };
        VtMarkDirty(vt, j->row);
    }
    g->cursor.col = (uint16_t)(j->col + 1 < vt->cols - 1 ? j->col + 1 : vt->cols - 1);
    g->wrap_pending = false;
    j->wide = false;
    j->cur_col = g->cursor.col;
    j->pending = false;
}

static void
VtJoinShaped(vt_state *vt, uint32_t cp, grapheme_props p)
{
    vt_join *j = &vt->join;
    grapheme_effect eff = UnicodeGraphemeEffect(VtJoinLastProps(j), cp, p);
    bool widen;
    grid *g;
    cell *slot;
    uint32_t buf[CLUSTERS_MAX_LEN];
    uint32_t one;
    size_t len, n;
    const uint32_t *cur;

    if (eff == GRAPHEME_EFFECT_IGNORE) {
        return;
    }
    widen = eff == GRAPHEME_EFFECT_WIDE && !j->wide;
    if (widen && j->col + 1 >= vt->cols && (!vt->flags.auto_wrap || vt->cols < 2)) {
        return;
    }
    j->state = UnicodeGraphemeAdvance(VtJoinBreakState(j), (grapheme_class)p.klass);
    j->last = p;
    if (j->len >= CLUSTERS_MAX_LEN) {
        return;
    }
    j->len++;
    if (widen) {
        VtWidenJoin(vt);
    } else if (eff == GRAPHEME_EFFECT_NARROW && j->wide) {
        VtNarrowJoin(vt);
    }
    if (vt->ghost) {
        return;
    }
    g = VtGrid(vt);
    slot = GridCellPtr(g, j->row, j->col);
    cur = GridStylesText(vt->styles, *slot, &one, &len);
    n = len < CLUSTERS_MAX_LEN - 1 ? len : CLUSTERS_MAX_LEN - 1;
    memcpy(buf, cur, n * sizeof *buf);
    buf[n] = cp;
    slot->codepoint = GridStylesInternCluster(vt->styles, buf, n + 1);
    if (j->base == KITTY_PLACEHOLDER) {
        VtStampPlaceholder(vt, slot);
    }
    GridNoteWrite(g, j->row, (uint16_t)(j->col + 1));
    VtMarkDirty(vt, j->row);
}

static void VtIch(vt_state *vt, uint16_t n);

static void
VtPrintCell(vt_state *vt, uint32_t mapped, grapheme_props p)
{
    uint16_t width = p.width;
    grid *g = VtGrid(vt);
    style_id id;
    cell *slot;
    uint16_t at;

    if (g->wrap_pending) {
        g->wrap_pending = false;
        if (vt->flags.auto_wrap) {
            VtDoWrap(vt);
            g = VtGrid(vt);
        }
    }
    if (g->cursor.col >= vt->cols) {
        if (vt->flags.auto_wrap) {
            VtDoWrap(vt);
            g = VtGrid(vt);
        } else {
            g->cursor.col = (uint16_t)(vt->cols - 1);
            width = 1;
        }
    }
    if (width == 2 && g->cursor.col + 1 >= vt->cols) {
        if (vt->flags.auto_wrap && g->cursor.col != 0) {
            VtDoWrap(vt);
            g = VtGrid(vt);
        }
        if (g->cursor.col + 1 >= vt->cols) {
            width = 1;
        }
    }
    if (vt->flags.insert_mode) {
        VtIch(vt, width);
    }
    g = VtGrid(vt);
    if (g->cursor.col >= vt->cols) {
        g->cursor.col = (uint16_t)(vt->cols - 1);
    }
    id = VtPenId(vt);
    slot = GridCellPtr(g, g->cursor.row, g->cursor.col);
    GridNoteWrite(g, g->cursor.row, g->cursor.col + width < vt->cols ? (uint16_t)(g->cursor.col + width) : vt->cols);
    *slot = (cell){ mapped, id };
    if (width == 2 && g->cursor.col + 1 < vt->cols) {
        slot[1] = (cell){ 0, id };
    }
    VtMarkDirty(vt, g->cursor.row);
    at = g->cursor.col;
    g->cursor.col = (uint16_t)(g->cursor.col + width);
    if (g->cursor.col >= vt->cols) {
        g->cursor.col = (uint16_t)(vt->cols - 1);
        g->wrap_pending = vt->flags.auto_wrap;
    } else {
        g->wrap_pending = false;
    }
    vt->last_cp = mapped;
    VtStartJoin(vt, g->cursor.row, at, g->cursor.col, g->wrap_pending, width == 2, mapped);
}

static void
VtPrintCodepoint(vt_state *vt, uint32_t cp)
{
    uint32_t mapped = VtCharsetsMap(&vt->charsets, cp);
    grapheme_props p = UnicodeGraphemeProps(mapped);

    if (vt->flags.grapheme_shaping) {
        if (VtJoinable(vt) && !UnicodeGraphemeBreaks(VtJoinBreakState(&vt->join),
                                                     (grapheme_class)VtJoinLastProps(&vt->join).klass,
                                                     (grapheme_class)p.klass)) {
            VtJoinShaped(vt, mapped, p);
            return;
        }
        if (!p.width) {
            return;
        }
    } else if (!p.width) {
        VtJoinMarks(vt, &mapped, 1);
        return;
    }
    VtPrintCell(vt, mapped, p);
}

static void
VtPrintPlain(vt_state *vt, str bytes)
{
    const uint8_t *rest = (const uint8_t *)bytes.ptr;
    size_t left = bytes.len;

    if (!VtPrintsPlain(vt)) {
        for (size_t i = 0; i < left; i++) {
            VtPrintCodepoint(vt, rest[i]);
        }
        return;
    }
    if (left && vt->flags.grapheme_shaping && VtJoinable(vt) &&
        VtJoinLastProps(&vt->join).klass == GRAPHEME_PREPEND) {
        VtPrintCodepoint(vt, rest[0]);
        rest++;
        left--;
    }
    while (left) {
        grid *g = VtGrid(vt);
        size_t n;
        uint16_t at;

        if (g->wrap_pending || g->cursor.col >= vt->cols) {
            VtPrintCodepoint(vt, rest[0]);
            rest++;
            left--;
            continue;
        }
        n = (size_t)(vt->cols - g->cursor.col) < left ? (size_t)(vt->cols - g->cursor.col) : left;
        at = (uint16_t)(g->cursor.col + n - 1);
        if (!vt->ghost) {
            style_id id = VtPenId(vt);
            cell *cells = GridCellPtr(g, g->cursor.row, g->cursor.col);

            GridNoteWrite(g, g->cursor.row, (uint16_t)(g->cursor.col + n));
            SimdWidenPairs(cells, rest, n, id);
            VtMarkDirty(vt, g->cursor.row);
        }
        g->cursor.col = (uint16_t)(g->cursor.col + n);
        if (g->cursor.col >= vt->cols) {
            g->cursor.col = (uint16_t)(vt->cols - 1);
            g->wrap_pending = vt->flags.auto_wrap;
        } else {
            g->wrap_pending = false;
        }
        vt->last_cp = rest[n - 1];
        VtStartJoin(vt, g->cursor.row, at, g->cursor.col, g->wrap_pending, false, rest[n - 1]);
        rest += n;
        left -= n;
    }
}

static inline __attribute__((always_inline)) void
VtSyncPrinted(vt_state *vt, uint16_t col, uint32_t cp, const bool paint)
{
    uint16_t w = UnicodeGraphemeProps(cp).width;

    vt->last_cp = cp;
    VtStartJoin(vt, VtGrid(vt)->cursor.row, (uint16_t)(col - w), col, false, w == 2, cp);
    if (paint) {
        VtFlushRow(vt, col);
    }
}

static inline __attribute__((always_inline)) size_t
VtPrintUtf8Fast(vt_state *vt, const utf8_mode mode, const bool paint, const bool shaping, str bytes, size_t start,
                uint32_t *buf)
{
    size_t i = start;
    uint16_t cols = vt->cols;
    grid *g = VtGrid(vt);
    cell *row = GridCellPtr(g, g->cursor.row, 0);
    style_id id = paint ? VtPenId(vt) : 0;
    uint16_t col = g->cursor.col;
    uint16_t limit = g->wrap_pending ? 0 : cols;
    uint16_t seg = col;
    grapheme_class prev = GRAPHEME_CONTROL;

    if (shaping && VtJoinable(vt)) {
        prev = (grapheme_class)VtJoinLastProps(&vt->join).klass;
    }
    for (;;) {
        utf8_run r = SimdUtf8DecodeRun(mode, (str){ bytes.ptr + i, bytes.len - i }, buf, VT_UTF8_CHUNK);
        size_t n = r.written;
        size_t k = 0;

        i += r.read;
        while (k < n) {
            size_t at = k;
            uint32_t v = 0;
            uint16_t w = 0;

            for (; at < n; at++) {
                grapheme_props p;
                bool joins;

                v = buf[at];
                p = UnicodeGraphemeProps(v);
                w = p.width;
                joins = shaping ? (w == 0 || !UnicodeGraphemeAlwaysBreaks(prev, (grapheme_class)p.klass)) : w == 0;
                if (!joins && col + w < limit) {
                    if (paint) {
                        row[col] = (cell){ v, id };
                        if (w == 2) {
                            row[col + 1] = (cell){ 0, id };
                        }
                    }
                    col = (uint16_t)(col + w);
                    if (shaping) {
                        prev = (grapheme_class)p.klass;
                    }
                    continue;
                }
                break;
            }
            if (at == n) {
                break;
            }
            g->cursor.col = col;
            if (col > seg) {
                VtSyncPrinted(vt, col, buf[at - 1], paint);
                seg = col;
            }
            if (!shaping && w == 0) {
                size_t e = at + 1;

                while (e < n && UnicodeGraphemeProps(buf[e]).width == 0) {
                    e++;
                }
                VtJoinMarks(vt, buf + at, e - at);
                k = e;
                continue;
            }
            VtPrintCodepoint(vt, v);
            g = VtGrid(vt);
            row = GridCellPtr(g, g->cursor.row, 0);
            if (paint) {
                id = VtPenId(vt);
            }
            col = g->cursor.col;
            limit = g->wrap_pending ? 0 : cols;
            seg = col;
            if (shaping) {
                prev = VtJoinable(vt) ? (grapheme_class)VtJoinLastProps(&vt->join).klass : GRAPHEME_CONTROL;
            }
            k = at + 1;
        }
        if (col > seg) {
            g->cursor.col = col;
            VtSyncPrinted(vt, col, buf[n - 1], paint);
            seg = col;
        }
        if (r.done) {
            break;
        }
    }
    return i;
}

static __attribute__((noinline)) size_t
VtPrintUtf8(vt_state *vt, str bytes, size_t start)
{
    uint32_t buf[VT_UTF8_CHUNK];
    bool shaping = vt->flags.grapheme_shaping;

    if (vt->flags.insert_mode || vt->charsets.single >= 0) {
        size_t i = start;

        for (;;) {
            utf8_run r = SimdUtf8DecodeRun(UTF8_NON_ASCII, (str){ bytes.ptr + i, bytes.len - i }, buf, VT_UTF8_CHUNK);

            i += r.read;
            for (size_t k = 0; k < r.written; k++) {
                VtPrintCodepoint(vt, buf[k]);
            }
            if (r.done) {
                return i;
            }
        }
    }
    if (VtCharsetsActive(&vt->charsets) == CHARSET_DEC_SPECIAL) {
        if (shaping) {
            return vt->ghost ? VtPrintUtf8Fast(vt, UTF8_NON_ASCII, false, true, bytes, start, buf)
                             : VtPrintUtf8Fast(vt, UTF8_NON_ASCII, true, true, bytes, start, buf);
        }
        return vt->ghost ? VtPrintUtf8Fast(vt, UTF8_NON_ASCII, false, false, bytes, start, buf)
                         : VtPrintUtf8Fast(vt, UTF8_NON_ASCII, true, false, bytes, start, buf);
    }
    if (shaping) {
        return vt->ghost ? VtPrintUtf8Fast(vt, UTF8_PRINTABLE, false, true, bytes, start, buf)
                         : VtPrintUtf8Fast(vt, UTF8_PRINTABLE, true, true, bytes, start, buf);
    }
    return vt->ghost ? VtPrintUtf8Fast(vt, UTF8_PRINTABLE, false, false, bytes, start, buf)
                     : VtPrintUtf8Fast(vt, UTF8_PRINTABLE, true, false, bytes, start, buf);
}

static void
VtFeedTextAt(vt_state *vt, str bytes, size_t start, bool known)
{
    size_t i = start;
    bool skip = known;

    while (i < bytes.len) {
        uint8_t c;

        if (!skip) {
            size_t n = SimdSkipOutRange((str){ bytes.ptr + i, bytes.len - i }, 0x20, 0x7E);

            if (n) {
                VtPrintPlain(vt, (str){ bytes.ptr + i, n });
            }
            i += n;
            if (i >= bytes.len) {
                break;
            }
        }
        skip = false;
        c = (uint8_t)bytes.ptr[i];
        if (c < 0x80) {
            VtC0Dispatch(vt, c);
            i++;
            continue;
        }
        i = VtPrintUtf8(vt, bytes, i);
    }
}

static void
VtFeedText(vt_state *vt, str bytes)
{
    VtFeedTextAt(vt, bytes, 0, false);
}

static inline __attribute__((always_inline)) void
VtFeedTextFrom(vt_state *vt, str bytes, uint16_t plain)
{
    if (plain) {
        VtPrintPlain(vt, (str){ bytes.ptr, plain });
    }
    VtFeedTextAt(vt, bytes, plain, plain != 0 && plain != RUN_MAX_PLAIN);
}

static bool
VtSkipDeadLine(vt_state *vt, str bytes)
{
    size_t end = bytes.len;
    str body;
    grid *g;
    bool bottom;
    uint32_t last = vt->last_cp;
    uint32_t buf[VT_UTF8_CHUNK];
    size_t i = 0;

    while (end > 0 && bytes.ptr[end - 1] == '\r') {
        end--;
    }
    if (end == bytes.len) {
        return false;
    }
    body = (str){ bytes.ptr, end };
    if (SimdSkipToLowerThan(body, 0x20) != body.len) {
        return false;
    }
    if (!VtCharsetsPlain(&vt->charsets) || vt->flags.grapheme_shaping) {
        return false;
    }
    g = VtGrid(vt);
    bottom = GridFullRegion(g) && g->cursor.row + 1 == vt->rows;
    if (vt->flags.auto_wrap && (!bottom || GraphicsKittyStoreHasPlacements(&vt->kitty))) {
        return false;
    }
    while (i < body.len) {
        if ((uint8_t)body.ptr[i] < 0x80) {
            size_t n = SimdSkipToGreaterThan((str){ body.ptr + i, body.len - i }, 0x7F);
            size_t j = i + n;

            while (j > i && (uint8_t)body.ptr[j - 1] == 0x7F) {
                j--;
            }
            if (j > i) {
                last = (uint8_t)body.ptr[j - 1];
            }
            i += n;
            continue;
        }
        {
            utf8_run r = SimdUtf8DecodeRun(UTF8_PRINTABLE, (str){ bytes.ptr + i, bytes.len - i }, buf, VT_UTF8_CHUNK);

            for (size_t k = r.written; k > 0; k--) {
                uint32_t cp = buf[k - 1];

                if (UnicodeGraphemeProps(cp).width != 0) {
                    last = cp;
                    break;
                }
            }
            i += r.read ? r.read : 1;
            if (i > end) {
                return false;
            }
        }
    }
    g->cursor.col = 0;
    g->wrap_pending = false;
    vt->last_cp = last;
    vt->join.ok = false;
    return true;
}

static __attribute__((noinline)) bool
VtFeedOverwrittenText(vt_state *vt, ring_batch *batch, size_t run_index, str slice)
{
    size_t cut = 0;
    size_t start = 0;
    bool proven;
    grid *g = VtGrid(vt);

    if (!VtPrintsPlain(vt) || vt->flags.grapheme_shaping || g->wrap_pending) {
        return false;
    }
    proven = RingBatchOverwritten(batch, run_index, (preparse_overwrite){ slice, &cut, g->cursor.col, vt->cols });
    if (!proven) {
        const char *cr = memchr(slice.ptr, '\r', slice.len);

        if (cr) {
            size_t at = (size_t)(cr - slice.ptr);

            if (SimdSkipOutRange((str){ slice.ptr, at }, 0x20, 0x7E) != at) {
                return false;
            }
            start = at + 1;
            proven = RingBatchOverwritten(
                batch, run_index, (preparse_overwrite){ { slice.ptr + start, slice.len - start }, &cut, 0, vt->cols });
        }
    }
    if (!proven) {
        return false;
    }
    if (start) {
        VtFeedText(vt, (str){ slice.ptr, start });
    }
    VtC0Dispatch(vt, '\r');
    VtFeedText(vt, (str){ slice.ptr + start + cut + 1, slice.len - (start + cut + 1) });
    return true;
}

static int64_t
VtImageBase(const vt_state *vt)
{
    const grid *g = VtGridConst(vt);

    return (int64_t)g->base - g->scroll;
}

static int64_t
VtOldestLine(const vt_state *vt)
{
    const grid *g = VtGridConst(vt);

    return (int64_t)g->base - (g->used > vt->rows ? g->used - vt->rows : 0);
}

static kitty_cursor
VtImageCursor(vt_state *vt)
{
    grid *g = VtGrid(vt);

    return (kitty_cursor){ g->cursor.row, g->cursor.col, (int64_t)g->base };
}

static void
VtFeedKitty(vt_state *vt, str bytes, const kitty_donor *donor)
{
    kitty_fed fed = GraphicsKittyStoreFeed(&vt->kitty, bytes, VtImageCursor(vt), vt->cols, vt->rows, vt->which, donor);

    if (fed.reply.len) {
        VtRespond(vt, fed.reply);
    }
    if (fed.moved) {
        grid *g = VtGrid(vt);

        g->cursor.row = fed.cursor.row;
        g->cursor.col = fed.cursor.col;
        g->wrap_pending = false;
    }
    if (fed.changed) {
        VtMarkDirtyAll(vt);
    }
}

static uint8_t *
VtDonatedTake(void *ctx, size_t *len)
{
    vt_donated *d = ctx;
    uint8_t *buf = RingBatchTakeStream(d->batch, d->run);

    if (buf) {
        *len = (size_t)d->run.off + d->run.len;
    }
    return buf;
}

static inline __attribute__((always_inline)) size_t
VtFeedImpl(vt_state *vt, const bool overwrite, ring_batch *batch)
{
    size_t next_csi = 0;

    for (size_t idx = 0; idx < batch->runs_len; idx++) {
        run r = batch->runs[idx];
        str slice = RingBatchBytes(batch, r);
        bool ghost;

        if (!RingBatchStep(batch, idx, &ghost)) {
            vt->ghost = false;
            return idx;
        }
        vt->ghost = ghost;
        if (overwrite && !ghost && r.kind == RUN_TEXT && slice.len >= PREPARSE_MIN_OVERWRITE_RUN &&
            VtFeedOverwrittenText(vt, batch, idx, slice)) {
            continue;
        }
        if (r.kind != RUN_TEXT && r.kind != RUN_CSI) {
            vt->join.ok = false;
        }
        switch (r.kind) {
        case RUN_TEXT:
            if (!ghost || !VtSkipDeadLine(vt, slice)) {
                VtFeedTextFrom(vt, slice, RunPlain(r));
            }
            break;
        case RUN_C0:
            if (slice.len) {
                VtC0Dispatch(vt, (uint8_t)slice.ptr[0]);
            }
            break;
        case RUN_ESC:
            VtEscDispatch(vt, slice);
            break;
        case RUN_CSI: {
            csi_seq seq;

            if (!RingBatchCsi(batch, next_csi, &seq)) {
                csi_bufs bufs;

                seq = CsiParse(slice, &bufs);
                next_csi++;
                CsiApply(&seq, vt);
                break;
            }
            next_csi++;
            CsiApply(&seq, vt);
            break;
        }
        case RUN_OSC:
            VtOscDispatch(vt, slice);
            break;
        case RUN_STR:
            if (GraphicsKittyIsPrefix(slice)) {
                vt_donated d = { batch, r };
                kitty_donor donor = { &d, r.off, VtDonatedTake };

                VtFeedKitty(vt, slice, (r.flags & RUN_STREAM) ? &donor : NULL);
            } else {
                VtDcsDispatch(vt, slice);
            }
            break;
        default:
            break;
        }
    }
    vt->ghost = false;
    return batch->runs_len;
}

static size_t
VtFeed(vt_state *vt, ring_batch *batch)
{
    if (RingBatchRetainsLive(batch) && batch->runs_len) {
        run first = batch->runs[0];
        run last = batch->runs[batch->runs_len - 1];

        if (!(first.flags & RUN_STREAM) && !(last.flags & RUN_STREAM) &&
            (size_t)last.off + last.len - first.off >= batch->runs_len * 64) {
            return VtFeedImpl(vt, true, batch);
        }
    }
    return VtFeedImpl(vt, false, batch);
}

static size_t
VtSinkFeed(void *ctx, ring_batch *batch)
{
    return VtFeed(ctx, batch);
}

static run_view
VtSinkView(void *ctx)
{
    const vt_state *vt = ctx;

    return (run_view){
        .rows = vt->rows,
        .alt = vt->which == 1,
        .full_region = { GridFullRegion(&vt->grids[0]), GridFullRegion(&vt->grids[1]) },
        .origin = vt->flags.origin_mode,
        .reverse_wrap = vt->flags.reverse_wrap,
    };
}

static ring_sink
VtSink(vt_state *vt)
{
    return (ring_sink){ vt, VtSinkFeed, VtSinkView };
}

static const cell *
VtRowCells(const vt_state *vt, uint16_t row)
{
    return GridViewRow(VtGridConst(vt), row);
}

static cell
VtCell(const vt_state *vt, uint16_t row, uint16_t col)
{
    return GridViewCellAt(VtGridConst(vt), row, col);
}

static void
VtViewScroll(vt_state *vt, int32_t delta)
{
    grid *g;
    uint32_t max_scroll;

    if (vt->which != 0) {
        return;
    }
    g = VtGrid(vt);
    max_scroll = g->used > vt->rows ? g->used - vt->rows : 0;
    if (delta > 0) {
        uint64_t s = (uint64_t)g->scroll + (uint32_t)delta;

        g->scroll = s < max_scroll ? (uint32_t)s : max_scroll;
    } else if (delta < 0) {
        uint32_t d = (uint32_t)-(int64_t)delta;

        g->scroll = g->scroll > d ? g->scroll - d : 0;
    }
    VtMarkDirtyAll(vt);
}

static void
VtViewBottom(vt_state *vt)
{
    if (vt->which != 0 || VtGrid(vt)->scroll == 0) {
        return;
    }
    VtGrid(vt)->scroll = 0;
    VtMarkDirtyAll(vt);
}

static cursor
VtCursor(const vt_state *vt)
{
    return VtGridConst(vt)->cursor;
}

static cursor
VtCursorCell(const vt_state *vt)
{
    cursor c = VtCursor(vt);
    uint16_t rmax = VtSatSub16(vt->rows, 1), cmax = VtSatSub16(vt->cols, 1);

    return (cursor){ c.row < rmax ? c.row : rmax, c.col < cmax ? c.col : cmax };
}

static bool
VtCursorVisible(const vt_state *vt)
{
    return vt->flags.cursor_visible;
}

static cursor_style
VtCursorStyle(const vt_state *vt)
{
    return vt->cursor_style;
}

static bool
VtAltScreen(const vt_state *vt)
{
    return vt->which == 1;
}

static uint32_t
VtScrollOffset(const vt_state *vt)
{
    return VtGridConst(vt)->scroll;
}

static void
VtDecodeImagesInBackground(vt_state *vt)
{
    vt->kitty.async_decode = true;
}

static bool
VtCollectImages(vt_state *vt)
{
    return GraphicsKittyStoreCollectDecoded(&vt->kitty);
}

static void
VtPrepareImages(vt_state *vt)
{
    GraphicsKittyStoreDecodeVisible(&vt->kitty, vt->which, VtImageBase(vt), vt->rows);
}

static uint16_t
VtPixelWidth(const vt_state *vt, bool window)
{
    if (window && vt->win_px_w) {
        return vt->win_px_w;
    }
    return VtSatMul16(vt->cols, vt->cell_px_w);
}

static uint16_t
VtPixelHeight(const vt_state *vt, bool window)
{
    if (window && vt->win_px_h) {
        return vt->win_px_h;
    }
    return VtSatMul16(vt->rows, vt->cell_px_h);
}

static void
VtReportSize(vt_state *vt)
{
    VtRespondFmt(vt, "\x1b[48;%u;%u;%u;%ut", (unsigned)vt->rows, (unsigned)vt->cols, (unsigned)VtPixelHeight(vt, true),
                 (unsigned)VtPixelWidth(vt, true));
}

static int
VtResize(vt_state *vt, uint16_t cols, uint16_t rows)
{
    grid_anchor anchors[KITTY_MAX_PLACEMENTS + 1];
    size_t n;
    bool keep_view;
    uint16_t old_cols = vt->cols;
    size_t dirty_len, tab_len;
    grid *g0 = &vt->grids[0];

    if (!cols || !rows || (cols == vt->cols && rows == vt->rows)) {
        return 0;
    }
    vt->join.ok = false;
    n = GraphicsKittyStoreAnchors(&vt->kitty, 0, anchors);
    keep_view = g0->scroll != 0;
    if (keep_view) {
        anchors[n] = (grid_anchor){ .row = (int64_t)g0->base - g0->scroll, .col = 0, .offset = GRID_NO_OFFSET };
    }
    if (GridResize(g0, cols, rows, g0->cap, true, anchors, n + keep_view)) {
        return -1;
    }
    if (keep_view) {
        int64_t offset = (int64_t)g0->base - anchors[n].row;
        int64_t max = g0->used > rows ? (int64_t)(g0->used - rows) : 0;

        offset = offset > 0 ? offset : 0;
        g0->scroll = (uint32_t)(offset < max ? offset : max);
    }
    GraphicsKittyStoreMoveTo(&vt->kitty, 0, anchors, n);
    if (GridResize(&vt->grids[1], cols, rows, rows, false, NULL, 0)) {
        return -1;
    }
    dirty_len = ((size_t)rows + 63) / 64;
    if (dirty_len != vt->line_dirty_len) {
        uint64_t *p = realloc(vt->line_dirty, dirty_len * sizeof *p);

        if (!p) {
            return -1;
        }
        vt->line_dirty = p;
        vt->line_dirty_len = dirty_len;
    }
    tab_len = ((size_t)cols + 63) / 64;
    if (tab_len != vt->tabs_len) {
        uint64_t *p = realloc(vt->tabs, tab_len * sizeof *p);

        if (!p) {
            return -1;
        }
        vt->tabs = p;
        vt->tabs_len = tab_len;
        VtDefaultTabs(vt->tabs, vt->tabs_len, cols);
    } else if (cols != old_cols) {
        VtDefaultTabs(vt->tabs, vt->tabs_len, cols);
    }
    vt->cols = cols;
    vt->rows = rows;
    VtMarkDirtyAll(vt);
    if (vt->flags.size_notifications) {
        VtReportSize(vt);
    }
    return 0;
}

static void
VtSetPixelSize(vt_state *vt, uint32_t cell_w, uint32_t cell_h, uint32_t win_w, uint32_t win_h)
{
    vt->cell_px_w = (uint16_t)(cell_w < UINT16_MAX ? cell_w : UINT16_MAX);
    vt->cell_px_h = (uint16_t)(cell_h < UINT16_MAX ? cell_h : UINT16_MAX);
    vt->win_px_w = (uint16_t)(win_w < UINT16_MAX ? win_w : UINT16_MAX);
    vt->win_px_h = (uint16_t)(win_h < UINT16_MAX ? win_h : UINT16_MAX);
    GraphicsKittyStoreSetCellSize(&vt->kitty, vt->cell_px_w, vt->cell_px_h);
}

static cursor_shape
VtPointer(const vt_state *vt)
{
    return vt->host.pointer;
}

static host_requests
VtTakeHostRequests(vt_state *vt)
{
    return VtOutboxTake(&vt->host);
}

static void
VtCup(vt_state *vt, uint16_t row1, uint16_t col1)
{
    grid *g = VtGrid(vt);
    uint16_t row = VtSatSub16(row1, 1);
    uint16_t col = VtSatSub16(col1, 1);

    if (vt->flags.origin_mode) {
        uint16_t r = VtSatAdd16(g->scroll_top, row);

        row = r < g->scroll_bottom ? r : g->scroll_bottom;
    } else {
        row = row < vt->rows - 1 ? row : (uint16_t)(vt->rows - 1);
    }
    g->wrap_pending = false;
    g->cursor.row = row;
    g->cursor.col = col < vt->cols - 1 ? col : (uint16_t)(vt->cols - 1);
}

static void
VtCuu(vt_state *vt, uint16_t count)
{
    grid *g = VtGrid(vt);
    uint16_t top = vt->flags.origin_mode ? g->scroll_top : 0;
    uint16_t room = VtSatSub16(g->cursor.row, top);

    g->wrap_pending = false;
    g->cursor.row = (uint16_t)(g->cursor.row - (count < room ? count : room));
}

static void
VtCud(vt_state *vt, uint16_t count)
{
    grid *g = VtGrid(vt);
    uint16_t bot = vt->flags.origin_mode ? g->scroll_bottom : (uint16_t)(vt->rows - 1);
    uint16_t room = VtSatSub16(bot, g->cursor.row);

    g->wrap_pending = false;
    g->cursor.row = (uint16_t)(g->cursor.row + (count < room ? count : room));
}

static void
VtCuf(vt_state *vt, uint16_t count)
{
    grid *g = VtGrid(vt);
    uint16_t c = VtSatAdd16(g->cursor.col, count);

    g->wrap_pending = false;
    g->cursor.col = c < vt->cols - 1 ? c : (uint16_t)(vt->cols - 1);
}

static void
VtCub(vt_state *vt, uint16_t count)
{
    grid *g = VtGrid(vt);

    g->wrap_pending = false;
    g->cursor.col = VtSatSub16(g->cursor.col, count);
}

static void
VtSetCol(vt_state *vt, uint16_t col)
{
    grid *g = VtGrid(vt);

    g->wrap_pending = false;
    g->cursor.col = col < vt->cols - 1 ? col : (uint16_t)(vt->cols - 1);
}

static void
VtCarriageReturn(vt_state *vt)
{
    grid *g = VtGrid(vt);

    g->wrap_pending = false;
    g->cursor.col = 0;
}

static void
VtTabForward(vt_state *vt, uint16_t count)
{
    for (uint16_t left = count; left > 0; left--) {
        grid *g = VtGrid(vt);
        uint16_t dest = (uint16_t)(vt->cols - 1);

        g->wrap_pending = false;
        for (uint32_t c = (uint32_t)g->cursor.col + 1; c < vt->cols; c++) {
            if (VtTabIsSet(vt, (uint16_t)c)) {
                dest = (uint16_t)c;
                break;
            }
        }
        g->cursor.col = dest;
    }
}

static void
VtTab(vt_state *vt)
{
    VtTabForward(vt, 1);
}

static void
VtTabBack(vt_state *vt, uint16_t count)
{
    grid *g = VtGrid(vt);
    uint16_t col = g->cursor.col;
    uint16_t left = count;
    uint16_t c = col;

    g->wrap_pending = false;
    if (col == 0) {
        return;
    }
    while (c > 0 && left > 0) {
        c--;
        if (VtTabIsSet(vt, c)) {
            col = c;
            left--;
        }
    }
    if (left) {
        col = 0;
    }
    g->cursor.col = col;
}

static void
VtSetTab(vt_state *vt)
{
    uint16_t col = VtGrid(vt)->cursor.col;

    if ((size_t)(col / 64) < vt->tabs_len) {
        vt->tabs[col / 64] |= 1ull << (col % 64);
    }
}

static void
VtTabClear(vt_state *vt, uint16_t mode)
{
    if (mode == 0) {
        uint16_t col = VtGrid(vt)->cursor.col;

        if ((size_t)(col / 64) < vt->tabs_len) {
            vt->tabs[col / 64] &= ~(1ull << (col % 64));
        }
    } else if (mode == 3) {
        memset(vt->tabs, 0, vt->tabs_len * sizeof *vt->tabs);
    }
}

static void
VtBackspace(vt_state *vt)
{
    grid *g = VtGrid(vt);

    if (g->wrap_pending) {
        g->wrap_pending = false;
        return;
    }
    if (g->cursor.col == 0) {
        if (vt->flags.reverse_wrap && vt->flags.auto_wrap && g->cursor.row > g->scroll_top) {
            g->cursor.row--;
            g->cursor.col = (uint16_t)(vt->cols - 1);
        }
        return;
    }
    g->cursor.col--;
}

static void
VtGoHome(vt_state *vt)
{
    grid *g = VtGrid(vt);

    g->wrap_pending = false;
    g->cursor.col = 0;
    g->cursor.row = vt->flags.origin_mode ? g->scroll_top : 0;
}

static void
VtRegionScrollUp(vt_state *vt, uint16_t n)
{
    grid *g = VtGrid(vt);

    vt->join.ok = false;
    if (vt->which == 0 && GridFullRegion(g)) {
        GridHistoryScrollUp(g, n);
        GraphicsKittyStoreExpire(&vt->kitty, 0, VtOldestLine(vt));
    } else {
        GridScrollUp(g, g->scroll_top, g->scroll_bottom, n);
        GraphicsKittyStoreScrollRegion(&vt->kitty, vt->which, (int64_t)g->base, g->scroll_top, g->scroll_bottom, n);
    }
    VtMarkDirtyAll(vt);
}

static void
VtRegionScrollDown(vt_state *vt, uint16_t n)
{
    grid *g = VtGrid(vt);

    vt->join.ok = false;
    GridScrollDown(g, g->scroll_top, g->scroll_bottom, n);
    VtMarkDirtyAll(vt);
}

static void
VtIndex(vt_state *vt)
{
    grid *g = VtGrid(vt);

    g->wrap_pending = false;
    if (vt->ghost && g->cursor.row == g->scroll_bottom && GridFullRegion(g) &&
        !GraphicsKittyStoreHasPlacements(&vt->kitty)) {
        return;
    }
    if (g->cursor.row == g->scroll_bottom) {
        VtRegionScrollUp(vt, 1);
    } else if (g->cursor.row + 1 < vt->rows) {
        g->cursor.row++;
    }
}

static void
VtReverseIndex(vt_state *vt)
{
    grid *g = VtGrid(vt);

    g->wrap_pending = false;
    if (g->cursor.row == g->scroll_top) {
        VtRegionScrollDown(vt, 1);
    } else if (g->cursor.row > 0) {
        g->cursor.row--;
    }
}

static void
VtDropScreenImages(vt_state *vt)
{
    GraphicsKittyStoreDropVisible(&vt->kitty, vt->which, (int64_t)VtGrid(vt)->base, vt->rows);
}

static void
VtEd(vt_state *vt, uint16_t mode)
{
    grid *g = VtGrid(vt);
    cell blank = GridBlankCell(g);

    switch (mode) {
    case 0:
        if (g->cursor.row == 0 && g->cursor.col == 0) {
            VtDropScreenImages(vt);
        }
        GridFillCells(GridRow(g, g->cursor.row) + g->cursor.col, (size_t)(vt->cols - g->cursor.col), blank);
        GridSetRowWrap(g, g->cursor.row, false);
        VtMarkDirty(vt, g->cursor.row);
        for (uint32_t r = (uint32_t)g->cursor.row + 1; r < vt->rows; r++) {
            GridClearRange(g, (uint16_t)r, 0, vt->cols);
            GridSetRowWrap(g, (uint16_t)r, false);
            VtMarkDirty(vt, (uint16_t)r);
        }
        break;
    case 1: {
        size_t end = (size_t)g->cursor.col + 1 < vt->cols ? (size_t)g->cursor.col + 1 : vt->cols;

        for (uint16_t r = 0; r < g->cursor.row; r++) {
            GridClearRange(g, r, 0, vt->cols);
            GridSetRowWrap(g, r, false);
            VtMarkDirty(vt, r);
        }
        GridFillCells(GridRow(g, g->cursor.row), end, blank);
        VtMarkDirty(vt, g->cursor.row);
        break;
    }
    case 3:
        if (vt->which == 0) {
            g->used = vt->rows;
            g->scroll = 0;
            GraphicsKittyStoreExpire(&vt->kitty, 0, (int64_t)g->base);
        }
        break;
    default:
        VtDropScreenImages(vt);
        for (uint16_t r = 0; r < vt->rows; r++) {
            GridClearRange(g, r, 0, vt->cols);
            GridSetRowWrap(g, r, false);
            VtMarkDirty(vt, r);
        }
        break;
    }
}

static void
VtEl(vt_state *vt, uint16_t mode)
{
    grid *g = VtGrid(vt);
    cell *line;
    cell blank;

    if (mode == 2) {
        GridClearRange(g, g->cursor.row, 0, vt->cols);
        VtMarkDirty(vt, g->cursor.row);
        return;
    }
    line = GridRow(g, g->cursor.row);
    blank = GridBlankCell(g);
    if (mode == 0) {
        GridFillCells(line + g->cursor.col, (size_t)(vt->cols - g->cursor.col), blank);
    } else if (mode == 1) {
        size_t end = (size_t)g->cursor.col + 1 < vt->cols ? (size_t)g->cursor.col + 1 : vt->cols;

        GridFillCells(line, end, blank);
    } else {
        GridFillCells(line, vt->cols, blank);
    }
    VtMarkDirty(vt, g->cursor.row);
}

static void
VtIch(vt_state *vt, uint16_t n)
{
    grid *g = VtGrid(vt);

    GridInsertCells(g, g->cursor.row, g->cursor.col, n);
    VtMarkDirty(vt, g->cursor.row);
}

static void
VtDch(vt_state *vt, uint16_t n)
{
    grid *g = VtGrid(vt);

    GridDeleteCells(g, g->cursor.row, g->cursor.col, n);
    VtMarkDirty(vt, g->cursor.row);
}

static void
VtEch(vt_state *vt, uint16_t n)
{
    grid *g = VtGrid(vt);
    uint16_t end = VtSatAdd16(g->cursor.col, n);

    end = end < vt->cols ? end : vt->cols;
    if (end > g->cursor.col) {
        GridFillCells(GridRow(g, g->cursor.row) + g->cursor.col, (size_t)(end - g->cursor.col), GridBlankCell(g));
        VtMarkDirty(vt, g->cursor.row);
    }
}

static void
VtIl(vt_state *vt, uint16_t n)
{
    grid *g = VtGrid(vt);

    if (g->cursor.row < g->scroll_top || g->cursor.row > g->scroll_bottom) {
        return;
    }
    GridScrollDown(g, g->cursor.row, g->scroll_bottom, n);
    VtMarkDirtyAll(vt);
}

static void
VtDl(vt_state *vt, uint16_t n)
{
    grid *g = VtGrid(vt);

    if (g->cursor.row < g->scroll_top || g->cursor.row > g->scroll_bottom) {
        return;
    }
    GridScrollUp(g, g->cursor.row, g->scroll_bottom, n);
    VtMarkDirtyAll(vt);
}

static void
VtRep(vt_state *vt, uint16_t n)
{
    uint32_t cp = vt->last_cp;

    if (cp >= 0x20 && cp <= 0x7E && VtPrintsPlain(vt)) {
        char buf[256];
        size_t left = n;

        memset(buf, (int)cp, sizeof buf);
        while (left) {
            size_t k = left < sizeof buf ? left : sizeof buf;

            VtPrintPlain(vt, (str){ buf, k });
            left -= k;
        }
        return;
    }
    for (uint16_t k = 0; k < n; k++) {
        VtPrintCodepoint(vt, cp);
    }
}

static void
VtDecstbm(vt_state *vt, uint16_t top, uint16_t bottom)
{
    csi_region region;
    grid *g;

    if (!CsiRegionOf(top, bottom, vt->rows, &region)) {
        return;
    }
    g = VtGrid(vt);
    g->scroll_top = (uint16_t)(region.top - 1);
    g->scroll_bottom = (uint16_t)(region.bottom - 1);
    VtGoHome(vt);
}

static void
VtSaveCursor(vt_state *vt)
{
    GridSaveCursor(VtGrid(vt));
}

static void
VtRestoreCursor(vt_state *vt)
{
    grid *g = VtGrid(vt);

    GridRestoreCursor(g);
    if (g->cursor.row >= vt->rows) {
        g->cursor.row = (uint16_t)(vt->rows - 1);
    }
    if (g->cursor.col >= vt->cols) {
        g->cursor.col = (uint16_t)(vt->cols - 1);
        g->wrap_pending = false;
    }
}

static void
VtSetPenColor(vt_state *vt, pen_target which, const color *c)
{
    grid *g = VtGrid(vt);

    if (which == PEN_FG) {
        g->pen.fg = c ? *c : vt->scheme.fg;
        g->pen.attrs = (attrs)(c ? g->pen.attrs | ATTR_FG_EXPLICIT : g->pen.attrs & ~ATTR_FG_EXPLICIT);
        g->pen.fg_index = -1;
    } else {
        g->pen.bg = c ? *c : vt->scheme.bg;
        g->pen.attrs = (attrs)(c ? g->pen.attrs | ATTR_BG_EXPLICIT : g->pen.attrs & ~ATTR_BG_EXPLICIT);
    }
}

static void
VtResetPen(vt_state *vt)
{
    VtGrid(vt)->pen = GridPenOf(&vt->scheme);
}

static void
VtSetUnderlineColor(vt_state *vt, color c)
{
    pen *p = &VtGrid(vt)->pen;

    p->ul = (rgb){ c.r, c.g, c.b };
    p->attrs |= ATTR_UL_COLOR;
}

static void
VtClearUnderlineColor(vt_state *vt)
{
    pen *p = &VtGrid(vt)->pen;

    p->ul = (rgb){ 0 };
    p->attrs &= (attrs)~ATTR_UL_COLOR;
}

static void
VtSetIndexColor(vt_state *vt, uint8_t idx, color c)
{
    vt->table[idx] = c;
    if (idx < 16) {
        vt->scheme.palette[idx] = c;
    }
    VtMarkDirtyAll(vt);
}

static void
VtResetIndexColor(vt_state *vt, uint8_t idx)
{
    VtSetIndexColor(vt, idx, GridColorSchemeColor(&vt->orig, idx));
}

static void
VtResetPalette(vt_state *vt)
{
    memcpy(vt->scheme.palette, vt->orig.palette, sizeof vt->scheme.palette);
    VtInitTable(vt);
    VtMarkDirtyAll(vt);
}

static void
VtSetMode(vt_state *vt, const uint32_t *params, size_t len, bool enable)
{
    for (size_t i = 0; i < len; i++) {
        if (params[i] == 4) {
            vt->flags.insert_mode = enable;
        }
    }
}

static int
VtFlagMode(vt_flags *f, uint32_t mode, int set)
{
    switch (mode) {
    case 1: VT_FLAG(app_cursor);
    case 7: VT_FLAG(auto_wrap);
    case 12: VT_FLAG(cursor_blink);
    case 45: VT_FLAG(reverse_wrap);
    case 66: VT_FLAG(app_keypad);
    case 80: VT_FLAG(sixel_display);
    case 1004: VT_FLAG(focus_event);
    case 1006: VT_FLAG(mouse_sgr);
    case 1007: VT_FLAG(alt_scroll);
    case 1015: VT_FLAG(mouse_urxvt);
    case 1016: VT_FLAG(mouse_pixels);
    case 1034: VT_FLAG(meta_eight_bit);
    case 1035: VT_FLAG(num_lock_modifier);
    case 1036: VT_FLAG(meta_esc_prefix);
    case 1070: VT_FLAG(sixel_private_palette);
    case 2004: VT_FLAG(bracket_paste);
    case 2026: VT_FLAG(sync_output);
    case 2027: VT_FLAG(grapheme_shaping);
    case 8452: VT_FLAG(sixel_cursor_right);
    case 737769: VT_FLAG(ime);
#ifdef _WIN32
    case 9001: VT_FLAG(win32_input);
#endif
    default: return -1;
    }
}

static void
VtSetAlt(vt_state *vt, bool on, bool save, bool wipe)
{
    vt->join.ok = false;
    if (on) {
        if (vt->which == 1) {
            return;
        }
        if (save) {
            VtSaveCursor(vt);
        }
        vt->which = 1;
        if (wipe) {
            GridReset(&vt->grids[1], &vt->scheme);
            GraphicsKittyStoreDropScreen(&vt->kitty, 1);
        }
    } else {
        if (vt->which == 0) {
            return;
        }
        vt->which = 0;
        if (save) {
            VtRestoreCursor(vt);
        }
    }
    VtMarkDirtyAll(vt);
}

static vt_mouse
VtMouseMode(vt_mouse cur, vt_mouse mode, bool enable)
{
    if (enable) {
        return mode;
    }
    return cur == mode ? MOUSE_OFF : cur;
}

static void
VtSetPrivate(vt_state *vt, const uint32_t *params, size_t len, bool enable)
{
    for (size_t i = 0; i < len; i++) {
        uint32_t p = params[i];

        if (VtFlagMode(&vt->flags, p, enable) >= 0) {
            continue;
        }
        switch (p) {
        case 5:
            if (vt->flags.reverse != enable) {
                vt->flags.reverse = enable;
                VtMarkDirtyAll(vt);
            }
            break;
        case 6:
            vt->flags.origin_mode = enable;
            VtGoHome(vt);
            break;
        case 25:
            if (vt->flags.cursor_visible != enable) {
                VtMarkDirty(vt, VtGrid(vt)->cursor.row);
            }
            vt->flags.cursor_visible = enable;
            break;
        case 47:
        case 1047: VtSetAlt(vt, enable, false, false); break;
        case 1000: vt->mouse = VtMouseMode(vt->mouse, MOUSE_BTN, enable); break;
        case 1002: vt->mouse = VtMouseMode(vt->mouse, MOUSE_DRAG, enable); break;
        case 1003: vt->mouse = VtMouseMode(vt->mouse, MOUSE_ANY, enable); break;
        case 1048:
            if (enable) {
                VtSaveCursor(vt);
            } else {
                VtRestoreCursor(vt);
            }
            break;
        case 1049: VtSetAlt(vt, enable, true, true); break;
        case 2031:
            vt->flags.report_theme = enable;
            if (enable) {
                VtReportTheme(vt);
            }
            break;
        case 2033:
            vt->flags.visibility_reports = enable;
            if (enable) {
                VtReportVisibility(vt);
            }
            break;
        case 2048:
            vt->flags.size_notifications = enable;
            if (enable) {
                VtReportSize(vt);
            }
            break;
        case 556:
            VtDebugApplyDec(&vt->debug.overlay, enable);
            VtMarkDirtyAll(vt);
            break;
        default: break;
        }
    }
}

static uint16_t
VtPrivateMode(const vt_state *vt, uint32_t n)
{
    vt_flags f = vt->flags;
    int flag = VtFlagMode(&f, n, -1);
    bool on;

    if (flag >= 0) {
        return flag ? 1 : 2;
    }
    switch (n) {
    case 5: on = vt->flags.reverse; break;
    case 6: on = vt->flags.origin_mode; break;
    case 9:
    case 67:
    case 1001:
    case 1005: return 4;
    case 25: on = vt->flags.cursor_visible; break;
    case 47:
    case 1047:
    case 1049: on = vt->which == 1; break;
    case 1000: on = vt->mouse == MOUSE_BTN; break;
    case 1002: on = vt->mouse == MOUSE_DRAG; break;
    case 1003: on = vt->mouse == MOUSE_ANY; break;
    case 2031: on = vt->flags.report_theme; break;
    case 2033: on = vt->flags.visibility_reports; break;
    case 2048: on = vt->flags.size_notifications; break;
    case 556:
        if (!DEBUG_LIVE) {
            return 0;
        }
        on = VtDebugOverlayAny(vt->debug.overlay);
        break;
    default: return 0;
    }
    return on ? 1 : 2;
}

static uint16_t
VtAnsiMode(const vt_state *vt, uint32_t n)
{
    if (n == 4) {
        return vt->flags.insert_mode ? 1 : 2;
    }
    return 0;
}

static void
VtSaveOnePrivate(vt_state *vt, uint32_t mode)
{
    uint16_t raw = VtPrivateMode(vt, mode);
    uint8_t val = raw == 0 ? 2 : (uint8_t)raw;
    int slot = -1;

    for (int i = 0; i < 32; i++) {
        if (vt->saved_mode[i] == mode && vt->saved_mode_val[i] != 0) {
            slot = i;
            break;
        }
        if (slot < 0 && vt->saved_mode_val[i] == 0) {
            slot = i;
        }
    }
    if (slot < 0) {
        slot = 31;
    }
    vt->saved_mode[slot] = mode;
    vt->saved_mode_val[slot] = val;
}

static void
VtSavePrivate(vt_state *vt, const uint32_t *params, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (params[i] == 1048) {
            VtSaveCursor(vt);
        } else if (params[i] != 0) {
            VtSaveOnePrivate(vt, params[i]);
        }
    }
}

static void
VtRestorePrivate(vt_state *vt, const uint32_t *params, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        uint32_t p = params[i];

        if (p == 0) {
            continue;
        }
        if (p == 1048) {
            VtRestoreCursor(vt);
            continue;
        }
        for (int k = 0; k < 32; k++) {
            if (vt->saved_mode[k] == p && vt->saved_mode_val[k] != 0) {
                VtSetPrivate(vt, &p, 1, vt->saved_mode_val[k] == 1);
                break;
            }
        }
    }
}

static void
VtSetModifyKeys(vt_state *vt, const uint32_t *params, size_t len)
{
    uint32_t pv;

    if (!len || params[0] != 4) {
        return;
    }
    pv = len > 1 ? params[1] : 0;
    vt->modify_other_keys = (uint8_t)(pv < 2 ? pv : 2);
}

static void
VtSetCursorStyle(vt_state *vt, uint32_t n)
{
    cursor_style style;
    bool blink;

    switch (n) {
    case 0:
    case 1:
    case 2: style = CURSOR_STYLE_BLOCK; break;
    case 3:
    case 4: style = CURSOR_STYLE_UNDERLINE; break;
    case 5:
    case 6: style = CURSOR_STYLE_BAR; break;
    default: return;
    }
    blink = n == 0 || n == 1 || n == 3 || n == 5;
    if (vt->cursor_style == style && vt->flags.cursor_blink == blink) {
        return;
    }
    vt->cursor_style = style;
    vt->flags.cursor_blink = blink;
    VtMarkDirty(vt, VtGrid(vt)->cursor.row);
}

static uint16_t
VtCursorStyleParam(const vt_state *vt)
{
    uint16_t steady = vt->cursor_style == CURSOR_STYLE_BLOCK ? 2 : vt->cursor_style == CURSOR_STYLE_UNDERLINE ? 4 : 6;

    return vt->flags.cursor_blink ? (uint16_t)(steady - 1) : steady;
}

static void
VtSoftReset(vt_state *vt)
{
    grid *g;

    vt->flags.origin_mode = false;
    vt->flags.auto_wrap = true;
    vt->flags.insert_mode = false;
    vt->flags.cursor_visible = true;
    vt->cursor_style = CURSOR_STYLE_BLOCK;
    vt->flags.cursor_blink = false;
    vt->flags.app_cursor = false;
    vt->flags.app_keypad = false;
    VtCharsetsInit(&vt->charsets);
    vt->flags.reverse_wrap = true;
    vt->last_cp = ' ';
    vt->join.ok = false;
    VtResetPen(vt);
    g = VtGrid(vt);
    g->wrap_pending = false;
    g->saved.cursor = (cursor){ 0 };
    g->saved.wrap_pending = false;
    g->saved.pen = GridPenOf(&vt->scheme);
    g->scroll_top = 0;
    g->scroll_bottom = (uint16_t)(vt->rows - 1);
    VtMarkDirty(vt, g->cursor.row);
}

static uint16_t
VtCursorReportRow(const vt_state *vt)
{
    const grid *g = VtGridConst(vt);
    uint16_t row = vt->flags.origin_mode ? VtSatSub16(g->cursor.row, g->scroll_top) : g->cursor.row;

    return (uint16_t)(row + 1);
}

static void
VtSetVisible(vt_state *vt, bool on)
{
    if (vt->visible == on) {
        return;
    }
    vt->visible = on;
    if (vt->flags.visibility_reports) {
        VtReportVisibility(vt);
    }
}

static void
VtSixelArea(const vt_state *vt, uint32_t *w, uint32_t *h)
{
    *w = VtPixelWidth(vt, false);
    *h = VtPixelHeight(vt, false);
}

static void
VtSixelMax(const vt_state *vt, uint32_t *w, uint32_t *h)
{
    uint32_t aw, ah;

    VtSixelArea(vt, &aw, &ah);
    if (vt->sixel.geo_w) {
        uint32_t cap = aw > SIXEL_MAX_DIM ? aw : SIXEL_MAX_DIM;

        aw = vt->sixel.geo_w < cap ? vt->sixel.geo_w : cap;
    }
    if (vt->sixel.geo_h) {
        uint32_t cap = ah > SIXEL_MAX_DIM ? ah : SIXEL_MAX_DIM;

        ah = vt->sixel.geo_h < cap ? vt->sixel.geo_h : cap;
    }
    *w = aw ? aw : 1;
    *h = ah ? ah : 1;
}

static void
VtXtsmgraphics(vt_state *vt, uint32_t pi, uint32_t pa, uint32_t pv, uint32_t pv2)
{
    uint32_t w, h;

    if (pi == 1) {
        switch (pa) {
        case 1: VtRespondFmt(vt, "\x1b[?1;0;%uS", (unsigned)vt->sixel.registers); break;
        case 2:
            vt->sixel.registers = 256;
            VtRespondFmt(vt, "\x1b[?1;0;256S");
            break;
        case 3:
            vt->sixel.registers = (uint16_t)(pv < 2 ? 2 : pv > 256 ? 256 : pv);
            VtRespondFmt(vt, "\x1b[?1;0;%uS", (unsigned)vt->sixel.registers);
            break;
        case 4: VtRespondFmt(vt, "\x1b[?1;0;256S"); break;
        default: VtRespondFmt(vt, "\x1b[?1;2;0S"); break;
        }
        return;
    }
    if (pi == 2) {
        switch (pa) {
        case 1:
            VtSixelMax(vt, &w, &h);
            VtRespondFmt(vt, "\x1b[?2;0;%u;%uS", (unsigned)w, (unsigned)h);
            break;
        case 2:
            vt->sixel.geo_w = 0;
            vt->sixel.geo_h = 0;
            VtSixelArea(vt, &w, &h);
            VtRespondFmt(vt, "\x1b[?2;0;%u;%uS", (unsigned)w, (unsigned)h);
            break;
        case 3:
            vt->sixel.geo_w = CsiSat16(pv);
            vt->sixel.geo_h = CsiSat16(pv2);
            VtSixelMax(vt, &w, &h);
            VtRespondFmt(vt, "\x1b[?2;0;%u;%uS", (unsigned)w, (unsigned)h);
            break;
        case 4:
            VtSixelArea(vt, &w, &h);
            VtRespondFmt(vt, "\x1b[?2;0;%u;%uS", (unsigned)w, (unsigned)h);
            break;
        default: VtRespondFmt(vt, "\x1b[?2;2;0S"); break;
        }
        return;
    }
    VtRespondFmt(vt, "\x1b[?%u;2;0S", (unsigned)pi);
}

static void
VtFeedSixel(vt_state *vt, sixel_header header, str bytes)
{
    str body = VtCtlStringPayload(bytes, header.body);
    uint32_t mw, mh;
    kitty_image img;
    kitty_span span;
    cursor cur;
    grid *g;

    if (!body.len) {
        return;
    }
    VtSixelMax(vt, &mw, &mh);
    if (!vt->sixel.has_palette || vt->flags.sixel_private_palette) {
        GraphicsSixelDefaultPalette(vt->sixel.palette);
        vt->sixel.has_palette = true;
    }
    if (!GraphicsKittySixelImage(body,
                                 (sixel_params){
                                     .transparent = header.transparent,
                                     .max_w = mw,
                                     .max_h = mh,
                                     .palette = vt->flags.sixel_private_palette ? NULL : vt->sixel.palette,
                                     .registers = vt->sixel.registers,
                                 },
                                 &img)) {
        return;
    }
    span = GraphicsKittyStoreSpanOf(&vt->kitty, img.width, img.height);
    cur = VtGrid(vt)->cursor;
    if (vt->flags.sixel_cursor_right && !vt->flags.sixel_display) {
        uint16_t need = CsiSat16(span.rows);
        uint16_t room = VtSatSub16(vt->rows, cur.row);

        if (need > room) {
            VtRegionScrollUp(vt, (uint16_t)(need - room));
            VtGrid(vt)->cursor.row = VtSatSub16(VtGrid(vt)->cursor.row, (uint16_t)(need - room));
            cur = VtGrid(vt)->cursor;
        }
    }
    if (!GraphicsKittyStorePlaceImage(&vt->kitty, img, VtImageCursor(vt), vt->which)) {
        return;
    }
    g = VtGrid(vt);
    g->wrap_pending = false;
    if (vt->flags.sixel_cursor_right) {
        uint16_t c = VtSatAdd16(cur.col, CsiSat16(span.cols));

        g->cursor.col = c < vt->cols - 1 ? c : (uint16_t)(vt->cols - 1);
    } else {
        uint16_t down = CsiSat16(span.rows);
        uint16_t r = cur.row;

        for (uint16_t k = 0; k < down; k++) {
            if (r == g->scroll_bottom) {
                if (!vt->flags.sixel_display) {
                    VtRegionScrollUp(vt, 1);
                }
            } else if (r + 1 < vt->rows) {
                r++;
            }
        }
        g->cursor.row = r;
        g->cursor.col = 0;
    }
    VtMarkDirtyAll(vt);
}

static uint16_t
VtKittyKeyboard(const vt_state *vt)
{
    return vt->kitty_kbd[vt->kitty_kbd_idx];
}

static void
VtKittyKbdQuery(vt_state *vt)
{
    VtRespondFmt(vt, "\x1b[?%uu", (unsigned)VtKittyKeyboard(vt));
}

static void
VtKittyKbdPush(vt_state *vt, uint32_t flags)
{
    uint8_t idx = vt->kitty_kbd_idx;

    idx = idx + 1 >= 8 ? 0 : (uint8_t)(idx + 1);
    vt->kitty_kbd[idx] = (uint16_t)(flags & KITTY_KEYS_SUPPORTED);
    vt->kitty_kbd_idx = idx;
}

static void
VtKittyKbdPop(vt_state *vt, uint32_t count)
{
    uint32_t n = count < 8 ? count : 8;
    uint8_t idx = vt->kitty_kbd_idx;

    for (uint32_t i = 0; i < n; i++) {
        vt->kitty_kbd[idx] = 0;
        idx = idx == 0 ? 7 : (uint8_t)(idx - 1);
    }
    vt->kitty_kbd_idx = idx;
}

static void
VtKittyKbdSet(vt_state *vt, uint32_t flags, uint32_t mode)
{
    uint16_t bits = (uint16_t)(flags & KITTY_KEYS_SUPPORTED);
    uint8_t idx = vt->kitty_kbd_idx;

    if (mode == 1) {
        vt->kitty_kbd[idx] = bits;
    } else if (mode == 2) {
        vt->kitty_kbd[idx] |= bits;
    } else if (mode == 3) {
        vt->kitty_kbd[idx] &= (uint16_t)~bits;
    }
}

static void
VtXtPushColors(vt_state *vt, uint32_t slot0)
{
    uint32_t slot = slot0 ? slot0 : (uint32_t)vt->color_stack_idx + 1;

    if (slot > 16) {
        slot = 16;
    }
    if (!slot) {
        return;
    }
    if (vt->color_stack_size < slot) {
        vt->color_stack_size = (uint8_t)slot;
    }
    vt->color_stack_idx = (uint8_t)slot;
    vt->color_stack[slot - 1].fg = vt->scheme.fg;
    vt->color_stack[slot - 1].bg = vt->scheme.bg;
    vt->color_stack[slot - 1].cursor = vt->scheme.cursor;
    memcpy(vt->color_stack[slot - 1].table, vt->table, sizeof vt->table);
}

static void
VtXtPopColors(vt_state *vt, uint32_t slot0)
{
    uint32_t slot = slot0 ? slot0 : vt->color_stack_idx;
    color_snap *snap;

    if (!slot || slot > vt->color_stack_size) {
        return;
    }
    snap = &vt->color_stack[slot - 1];
    VtSetDefaultColor(vt, true, snap->fg);
    VtSetDefaultColor(vt, false, snap->bg);
    vt->scheme.cursor = snap->cursor;
    memcpy(vt->table, snap->table, sizeof vt->table);
    memcpy(vt->scheme.palette, snap->table, sizeof vt->scheme.palette);
    vt->color_stack_idx = (uint8_t)(slot - 1);
    VtMarkDirtyAll(vt);
}

static void
VtXtReportColors(vt_state *vt)
{
    VtRespondFmt(vt, "\x1b[?%u;%u#Q", (unsigned)vt->color_stack_idx, (unsigned)vt->color_stack_size);
}

static void
VtDecaln(vt_state *vt)
{
    grid *g = VtGrid(vt);
    style_id id;

    g->scroll_top = 0;
    g->scroll_bottom = (uint16_t)(vt->rows - 1);
    id = VtPenId(vt);
    for (uint16_t r = 0; r < vt->rows; r++) {
        GridFillCells(GridRow(g, r), vt->cols, (cell){ 'E', id });
        VtMarkDirty(vt, r);
    }
    VtGoHome(vt);
}

static uint16_t
VtRowRelToAbs(const vt_state *vt, uint32_t rel)
{
    uint16_t r = (uint16_t)(rel < 65535 ? rel : 65535);
    const grid *g = VtGridConst(vt);

    if (vt->flags.origin_mode) {
        uint16_t a = VtSatAdd16(g->scroll_top, r);

        return a < g->scroll_bottom ? a : g->scroll_bottom;
    }
    return r < vt->rows - 1 ? r : (uint16_t)(vt->rows - 1);
}

static bool
VtRectArea(const vt_state *vt, vt_rect rect, uint16_t *top, uint16_t *left, uint16_t *bottom, uint16_t *right)
{
    uint32_t cmax = (uint32_t)vt->cols - 1;
    uint16_t l = (uint16_t)(rect.left < cmax ? rect.left : cmax);
    uint16_t rr = (uint16_t)(rect.right < cmax ? rect.right : cmax);

    if (rect.top > rect.bottom || l > rr) {
        return false;
    }
    *top = VtRowRelToAbs(vt, rect.top);
    *left = l;
    *bottom = VtRowRelToAbs(vt, rect.bottom);
    *right = rr;
    return true;
}

static attrs
VtToggledUnderline(attrs a)
{
    return GridAttrsWithUnderline(a, GridAttrsUnderline(a) == UNDERLINE_NONE ? UNDERLINE_SINGLE : UNDERLINE_NONE);
}

static void
VtChangeAttrs(vt_state *vt, vt_rect rect, const uint32_t *list, size_t len, bool toggle)
{
    uint16_t top, left, bottom, right;

    if (!VtRectArea(vt, rect, &top, &left, &bottom, &right)) {
        return;
    }
    for (uint32_t r = top; r <= bottom; r++) {
        for (uint32_t c = left; c <= right; c++) {
            cell *slot = GridGetCell(VtGrid(vt), (uint16_t)r, (uint16_t)c);
            style st = GridStylesOf(vt->styles, *slot);
            attrs a = st.attrs;

            for (size_t i = 0; i < len; i++) {
                switch (list[i]) {
                case 0:
                    if (toggle) {
                        a ^= ATTR_BOLD;
                        a = VtToggledUnderline(a);
                        a ^= ATTR_BLINK;
                        a ^= ATTR_INVERSE;
                    } else {
                        a &= (attrs)~(ATTR_BOLD | ATTR_UNDERLINE | ATTR_BLINK | ATTR_INVERSE);
                    }
                    break;
                case 1: a = toggle ? a ^ ATTR_BOLD : a | ATTR_BOLD; break;
                case 4:
                    if (toggle) {
                        a = VtToggledUnderline(a);
                    } else if (GridAttrsUnderline(a) == UNDERLINE_NONE) {
                        a = GridAttrsWithUnderline(a, UNDERLINE_SINGLE);
                    }
                    break;
                case 5: a = toggle ? a ^ ATTR_BLINK : a | ATTR_BLINK; break;
                case 7: a = toggle ? a ^ ATTR_INVERSE : a | ATTR_INVERSE; break;
                case 22:
                    if (!toggle) {
                        a &= (attrs)~ATTR_BOLD;
                    }
                    break;
                case 24:
                    if (!toggle) {
                        a &= (attrs)~ATTR_UNDERLINE;
                    }
                    break;
                case 25:
                    if (!toggle) {
                        a &= (attrs)~ATTR_BLINK;
                    }
                    break;
                case 27:
                    if (!toggle) {
                        a &= (attrs)~ATTR_INVERSE;
                    }
                    break;
                default: break;
                }
            }
            st.attrs = a;
            {
                style_id id = GridStylesIntern(vt->styles, st);

                slot->style = id;
            }
        }
        VtMarkDirty(vt, (uint16_t)r);
    }
}

static void
VtDeccara(vt_state *vt, vt_rect rect, const uint32_t *list, size_t len)
{
    VtChangeAttrs(vt, rect, list, len, false);
}

static void
VtDecrara(vt_state *vt, vt_rect rect, const uint32_t *list, size_t len)
{
    VtChangeAttrs(vt, rect, list, len, true);
}

static void
VtDeccra(vt_state *vt, vt_rect rect, uint32_t dst_top_rel, uint32_t dst_left_col)
{
    uint16_t top, left, bottom, right;
    uint32_t cmax = (uint32_t)vt->cols - 1;
    uint16_t dst_left, height, width, dst_top, dst_bottom, dst_right, row_count, cell_count;

    if (!VtRectArea(vt, rect, &top, &left, &bottom, &right)) {
        return;
    }
    dst_left = (uint16_t)(dst_left_col < cmax ? dst_left_col : cmax);
    height = (uint16_t)(bottom - top + 1);
    width = (uint16_t)(right - left + 1);
    dst_top = VtRowRelToAbs(vt, dst_top_rel);
    dst_bottom = VtRowRelToAbs(vt, (uint32_t)(dst_top_rel + (uint64_t)(height - 1) > UINT32_MAX
                                                   ? UINT32_MAX
                                                   : dst_top_rel + (uint32_t)(height - 1)));
    dst_right = VtSatAdd16(dst_left, (uint16_t)(width - 1));
    dst_right = dst_right < cmax ? dst_right : (uint16_t)cmax;
    if (dst_left > dst_right || dst_top > dst_bottom) {
        return;
    }
    row_count = (uint16_t)((bottom - top < dst_bottom - dst_top ? bottom - top : dst_bottom - dst_top) + 1);
    cell_count = (uint16_t)((right - left < dst_right - dst_left ? right - left : dst_right - dst_left) + 1);
    for (uint16_t k = 0; k < row_count; k++) {
        uint16_t r = dst_top > top ? (uint16_t)(row_count - 1 - k) : k;

        memmove(GridRow(VtGrid(vt), (uint16_t)(dst_top + r)) + dst_left, GridRow(VtGrid(vt), (uint16_t)(top + r)) + left,
                cell_count * sizeof(cell));
        VtMarkDirty(vt, (uint16_t)(dst_top + r));
    }
}

static void
VtDecfra(vt_state *vt, uint32_t ch, vt_rect rect)
{
    uint16_t top, left, bottom, right;
    grid *g;
    style_id id;

    if (!((ch >= 32 && ch <= 126) || (ch >= 160 && ch <= 255))) {
        return;
    }
    if (!VtRectArea(vt, rect, &top, &left, &bottom, &right)) {
        return;
    }
    g = VtGrid(vt);
    id = VtPenId(vt);
    for (uint32_t r = top; r <= bottom; r++) {
        for (uint32_t c = left; c <= right; c++) {
            *GridGetCell(g, (uint16_t)r, (uint16_t)c) = (cell){ ch, id };
        }
        VtMarkDirty(vt, (uint16_t)r);
    }
}

static void
VtDecera(vt_state *vt, vt_rect rect)
{
    uint16_t top, left, bottom, right;
    cell blank;

    if (!VtRectArea(vt, rect, &top, &left, &bottom, &right)) {
        return;
    }
    blank = GridBlankCell(VtGrid(vt));
    for (uint32_t r = top; r <= bottom; r++) {
        GridFillCells(GridRow(VtGrid(vt), (uint16_t)r) + left, (size_t)(right - left + 1), blank);
        VtMarkDirty(vt, (uint16_t)r);
    }
}

static void
VtC0Dispatch(vt_state *vt, uint8_t byte)
{
    vt->join.ok = false;
    switch (byte) {
    case 0x08: VtBackspace(vt); break;
    case 0x09: VtTab(vt); break;
    case 0x0A:
    case 0x0B:
    case 0x0C: VtIndex(vt); break;
    case 0x0D: VtCarriageReturn(vt); break;
    case 0x0E: vt->charsets.gl = 1; break;
    case 0x0F: vt->charsets.gl = 0; break;
    default: break;
    }
}

static void
VtEscDispatch(vt_state *vt, str bytes)
{
    if (bytes.len < 2 || bytes.ptr[0] != 0x1b) {
        return;
    }
    switch (bytes.ptr[1]) {
    case 'D': VtIndex(vt); break;
    case 'E':
        VtCarriageReturn(vt);
        VtIndex(vt);
        break;
    case 'H': VtSetTab(vt); break;
    case 'M': VtReverseIndex(vt); break;
    case 'N': vt->charsets.single = 2; break;
    case 'O': vt->charsets.single = 3; break;
    case '7': VtSaveCursor(vt); break;
    case '8': VtRestoreCursor(vt); break;
    case 'c': VtReset(vt); break;
    case 'n': vt->charsets.gl = 2; break;
    case 'o': vt->charsets.gl = 3; break;
    case '=': vt->flags.app_keypad = true; break;
    case '>': vt->flags.app_keypad = false; break;
    case '(':
    case ')':
    case '*':
    case '+':
        if (bytes.len >= 3) {
            vt->charsets.g[bytes.ptr[1] - '('] = VtCharsetOf((uint8_t)bytes.ptr[2]);
        }
        break;
    case '#':
        if (bytes.len >= 3 && bytes.ptr[2] == '8') {
            VtDecaln(vt);
        }
        break;
    default: break;
    }
}

static size_t
VtDcsAppend(char *buf, size_t cap, size_t n, const char *s)
{
    size_t len = strlen(s);

    if (n + len + 1 > cap) {
        return n;
    }
    memcpy(buf + n, s, len);
    buf[n + len] = ';';
    return n + len + 1;
}

static void
VtDcsDecrqssSgr(vt_state *vt)
{
    char buf[128];
    char tmp[24];
    size_t n = 0;
    const pen *p = &VtGrid(vt)->pen;
    attrs a = p->attrs;
    underline u = GridAttrsUnderline(a);

    n = VtDcsAppend(buf, sizeof buf, n, "0");
    if (a & ATTR_BOLD) {
        n = VtDcsAppend(buf, sizeof buf, n, "1");
    }
    if (a & ATTR_DIM) {
        n = VtDcsAppend(buf, sizeof buf, n, "2");
    }
    if (a & ATTR_ITALIC) {
        n = VtDcsAppend(buf, sizeof buf, n, "3");
    }
    if (u == UNDERLINE_SINGLE) {
        n = VtDcsAppend(buf, sizeof buf, n, "4");
    } else if (u != UNDERLINE_NONE) {
        stbsp_snprintf(tmp, sizeof tmp, "4:%d", (int)u);
        n = VtDcsAppend(buf, sizeof buf, n, tmp);
    }
    if (a & ATTR_BLINK) {
        n = VtDcsAppend(buf, sizeof buf, n, "5");
    }
    if (a & ATTR_INVERSE) {
        n = VtDcsAppend(buf, sizeof buf, n, "7");
    }
    if (a & ATTR_HIDDEN) {
        n = VtDcsAppend(buf, sizeof buf, n, "8");
    }
    if (a & ATTR_STRIKETHROUGH) {
        n = VtDcsAppend(buf, sizeof buf, n, "9");
    }
    if (p->fg_index >= 0) {
        stbsp_snprintf(tmp, sizeof tmp, "38:5:%d", (int)p->fg_index);
        n = VtDcsAppend(buf, sizeof buf, n, tmp);
    } else if (a & ATTR_FG_EXPLICIT) {
        stbsp_snprintf(tmp, sizeof tmp, "38:2::%u:%u:%u", p->fg.r, p->fg.g, p->fg.b);
        n = VtDcsAppend(buf, sizeof buf, n, tmp);
    }
    if (a & ATTR_BG_EXPLICIT) {
        stbsp_snprintf(tmp, sizeof tmp, "48:2::%u:%u:%u", p->bg.r, p->bg.g, p->bg.b);
        n = VtDcsAppend(buf, sizeof buf, n, tmp);
    }
    if (a & ATTR_UL_COLOR) {
        stbsp_snprintf(tmp, sizeof tmp, "58:2::%u:%u:%u", p->ul.r, p->ul.g, p->ul.b);
        n = VtDcsAppend(buf, sizeof buf, n, tmp);
    }
    if (n > 0) {
        n--;
    }
    if (n < sizeof buf) {
        buf[n++] = 'm';
    }
    VtRespond(vt, STR("\x1bP1$r"));
    VtRespond(vt, (str){ buf, n });
    VtRespond(vt, STR("\x1b\\"));
}

static void
VtDcsDecrqss(vt_state *vt, str query)
{
    if (StrEq(query, STR("r"))) {
        const grid *g = VtGridConst(vt);

        VtRespondFmt(vt, "\x1bP1$r%u;%ur\x1b\\", (unsigned)g->scroll_top + 1, (unsigned)g->scroll_bottom + 1);
        return;
    }
    if (StrEq(query, STR("m"))) {
        VtDcsDecrqssSgr(vt);
        return;
    }
    if (StrEq(query, STR(" q"))) {
        VtRespondFmt(vt, "\x1bP1$r%u q\x1b\\", (unsigned)VtCursorStyleParam(vt));
        return;
    }
    VtRespond(vt, STR("\x1bP0$r\x1b\\"));
}

static void
VtDcsXtgettcap(vt_state *vt, str query)
{
    static const char hex[] = "0123456789ABCDEF";
    str rest = query, hexname;

    while (StrSplit(&rest, ';', &hexname)) {
        char name[32];
        size_t name_len = hexname.len / 2;
        const char *found = NULL;
        bool ok = hexname.len % 2 == 0 && name_len <= sizeof name;

        if (!hexname.len) {
            continue;
        }
        for (size_t i = 0; ok && i < name_len; i++) {
            int hi = StrDigit(hexname.ptr[2 * i], 16), lo = StrDigit(hexname.ptr[2 * i + 1], 16);

            ok = hi >= 0 && lo >= 0;
            name[i] = (char)(hi << 4 | lo);
        }
        if (ok) {
            for (size_t i = 0; i < sizeof vt_caps / sizeof *vt_caps; i++) {
                if (StrEq((str){ name, name_len }, StrCstr(vt_caps[i].name))) {
                    found = vt_caps[i].value;
                    break;
                }
            }
        }
        if (found) {
            char hv[64];
            size_t hn = 0;

            for (const char *c = found; *c && hn + 2 <= sizeof hv; c++) {
                hv[hn++] = hex[(uint8_t)*c >> 4];
                hv[hn++] = hex[(uint8_t)*c & 0xF];
            }
            VtRespond(vt, STR("\x1bP1+r"));
            VtRespond(vt, hexname);
            VtRespond(vt, STR("="));
            VtRespond(vt, (str){ hv, hn });
            VtRespond(vt, STR("\x1b\\"));
        } else {
            VtRespond(vt, STR("\x1bP0+r"));
            VtRespond(vt, hexname);
            VtRespond(vt, STR("\x1b\\"));
        }
    }
}

static void
VtDcsDispatch(vt_state *vt, str bytes)
{
    size_t i = 2;
    uint8_t priv = 0;
    sixel_header header;

    if (bytes.len < 3 || bytes.ptr[0] != 0x1b || bytes.ptr[1] != 'P') {
        return;
    }
    if (i < bytes.len) {
        uint8_t b = (uint8_t)bytes.ptr[i];

        if ((b >= 0x20 && b <= 0x2F) || (b >= 0x3C && b <= 0x3F)) {
            priv = b;
            i++;
        }
    }
    switch (priv) {
    case '$':
        if (i < bytes.len && bytes.ptr[i] == 'q') {
            VtDcsDecrqss(vt, VtCtlStringPayload(bytes, i + 1));
        }
        break;
    case '=': {
        uint16_t p = 0;

        while (i < bytes.len && bytes.ptr[i] >= '0' && bytes.ptr[i] <= '9') {
            p = (uint16_t)(p * 10 + (bytes.ptr[i] - '0'));
            i++;
        }
        if (i < bytes.len && bytes.ptr[i] == 's') {
            if (p == 1) {
                vt->flags.sync_output = true;
            }
            if (p == 2) {
                vt->flags.sync_output = false;
            }
        }
        break;
    }
    case '+':
        if (i < bytes.len && bytes.ptr[i] == 'q') {
            VtDcsXtgettcap(vt, VtCtlStringPayload(bytes, i + 1));
        }
        break;
    default:
        if (GraphicsSixelHeader(bytes, &header)) {
            VtFeedSixel(vt, header, bytes);
        }
        break;
    }
}

static bool
VtHexNibble(char c, uint8_t *out)
{
    int d = StrDigit(c, 16);

    if (d < 0) {
        return false;
    }
    *out = (uint8_t)d;
    return true;
}

static bool
VtHexByte(const char *s, uint8_t *out)
{
    uint8_t hi, lo;

    if (!VtHexNibble(s[0], &hi) || !VtHexNibble(s[1], &lo)) {
        return false;
    }
    *out = (uint8_t)(hi << 4 | lo);
    return true;
}

static bool
VtHexComp(str s, uint8_t *out)
{
    uint64_t v;

    if (!StrParseInt(s, 16, UINT32_MAX, &v)) {
        return false;
    }
    switch (s.len) {
    case 1: *out = (uint8_t)(v * 17); return true;
    case 2: *out = (uint8_t)v; return true;
    case 3: *out = (uint8_t)(v >> 4); return true;
    case 4: *out = (uint8_t)(v >> 8); return true;
    default: return false;
    }
}

static bool
VtParseColorSpec(str s, color *out)
{
    str t = StrTrimSet(s, STR(" \t"));
    color c = { 0, 0, 0, 255 };

    if (StrStartsWith(t, STR("rgba:")) || StrStartsWith(t, STR("rgb:"))) {
        bool alpha = StrStartsWith(t, STR("rgba:"));
        str rest = { t.ptr + (alpha ? 5 : 4), t.len - (alpha ? 5 : 4) };
        str part[4];

        for (int k = 0; k < (alpha ? 4 : 3); k++) {
            if (!StrSplit(&rest, '/', &part[k])) {
                return false;
            }
        }
        if (!VtHexComp(part[0], &c.r) || !VtHexComp(part[1], &c.g) || !VtHexComp(part[2], &c.b) ||
            (alpha && !VtHexComp(part[3], &c.a))) {
            return false;
        }
        *out = c;
        return true;
    }
    if (t.len && t.ptr[0] == '#') {
        t.ptr++;
        t.len--;
    }
    switch (t.len) {
    case 3: {
        uint8_t r, g, b;

        if (!VtHexNibble(t.ptr[0], &r) || !VtHexNibble(t.ptr[1], &g) || !VtHexNibble(t.ptr[2], &b)) {
            return false;
        }
        c.r = (uint8_t)(r * 17);
        c.g = (uint8_t)(g * 17);
        c.b = (uint8_t)(b * 17);
        break;
    }
    case 6:
    case 8:
        if (!VtHexByte(t.ptr, &c.r) || !VtHexByte(t.ptr + 2, &c.g) || !VtHexByte(t.ptr + 4, &c.b) ||
            (t.len == 8 && !VtHexByte(t.ptr + 6, &c.a))) {
            return false;
        }
        break;
    case 12:
        if (!VtHexByte(t.ptr, &c.r) || !VtHexByte(t.ptr + 4, &c.g) || !VtHexByte(t.ptr + 8, &c.b)) {
            return false;
        }
        break;
    default: return false;
    }
    *out = c;
    return true;
}

static void
VtOscReplyColor(vt_state *vt, const char *prefix, color c, str raw)
{
    str term = VtCtlStringTerminator(raw);

    VtRespondFmt(vt, "\x1b]%s;rgb:%02x%02x/%02x%02x/%02x%02x%.*s", prefix, c.r, c.r, c.g, c.g, c.b, c.b, (int)term.len,
                 term.ptr);
}

static void
VtOscNotify(vt_state *vt, str title, str body)
{
    VtOutboxNotify(&vt->host, title, body);
}

static void
VtOsc4(vt_state *vt, str payload, str raw)
{
    str rest = payload;

    while (rest.len) {
        uint64_t idx;
        str num, spec;
        color c;

        if (!StrCut(rest, ';', &num, &rest) || !StrParseInt(num, 10, UINT16_MAX, &idx)) {
            break;
        }
        spec = StrChop(&rest, ';');
        if (idx > 255) {
            break;
        }
        if (StrEq(spec, STR("?"))) {
            char prefix[8];

            stbsp_snprintf(prefix, sizeof prefix, "4;%u", (unsigned)idx);
            VtOscReplyColor(vt, prefix, vt->table[idx], raw);
        } else if (VtParseColorSpec(spec, &c)) {
            VtSetIndexColor(vt, (uint8_t)idx, c);
        }
    }
}

static void
VtOsc104(vt_state *vt, str payload)
{
    str rest = payload, part;

    if (!payload.len) {
        VtResetPalette(vt);
        return;
    }
    while (StrSplit(&rest, ';', &part)) {
        uint64_t idx;

        if (part.len && StrParseInt(part, 10, UINT8_MAX, &idx)) {
            VtResetIndexColor(vt, (uint8_t)idx);
        }
    }
    VtMarkDirtyAll(vt);
}

static void
VtOscSetDynamic(vt_state *vt, vt_dynamic which, const color *c)
{
    switch (which) {
    case VT_DYN_FG: VtSetDefaultColor(vt, true, c ? *c : vt->orig.fg); break;
    case VT_DYN_BG: VtSetDefaultColor(vt, false, c ? *c : vt->orig.bg); break;
    case VT_DYN_CURSOR: vt->scheme.cursor = c ? *c : vt->orig.cursor; break;
    case VT_DYN_SEL_FG:
        vt->has_sel_fg = c != NULL;
        if (c) {
            vt->sel_fg = *c;
        }
        break;
    case VT_DYN_SEL_BG:
        vt->has_sel_bg = c != NULL;
        if (c) {
            vt->sel_bg = *c;
        }
        break;
    }
    VtMarkDirtyAll(vt);
}

static void
VtOscColor(vt_state *vt, str payload, str raw, vt_dynamic which)
{
    color c;

    if (StrEq(payload, STR("?"))) {
        char prefix[8];

        switch (which) {
        case VT_DYN_FG: c = vt->scheme.fg; break;
        case VT_DYN_BG: c = vt->scheme.bg; break;
        case VT_DYN_CURSOR: c = vt->scheme.cursor; break;
        case VT_DYN_SEL_FG: c = vt->has_sel_fg ? vt->sel_fg : vt->scheme.fg; break;
        default: c = vt->has_sel_bg ? vt->sel_bg : vt->scheme.bg; break;
        }
        stbsp_snprintf(prefix, sizeof prefix, "%u", (unsigned)which);
        VtOscReplyColor(vt, prefix, c, raw);
        return;
    }
    if (VtParseColorSpec(payload, &c)) {
        VtOscSetDynamic(vt, which, &c);
    }
}

static void
VtOsc8(vt_state *vt, str payload)
{
    str params, uri;

    if (!StrCut(payload, ';', &params, &uri)) {
        vt->flags.osc8 = false;
        return;
    }
    vt->flags.osc8 = uri.len > 0;
    vt->link_id = uri.len ? VtHyperlinksIntern(&vt->hyperlinks, uri, vt->styles, vt->link_id) : 0;
}

static void
VtOsc9(vt_state *vt, str payload)
{
    if (StrStartsWith(payload, STR("4;")) || StrStartsWith(payload, STR("9;")) || !payload.len) {
        return;
    }
    VtOscNotify(vt, STR(""), payload);
}

static bool
VtKittyNotifyParam(str params, str want, bool prefix)
{
    str rest = params, kv;

    while (StrSplit(&rest, ':', &kv)) {
        if (prefix ? StrStartsWith(kv, want) : StrEq(kv, want)) {
            return true;
        }
    }
    return false;
}

static void
VtOsc99(vt_state *vt, str payload)
{
    str params, text;
    bool semi;

    if (!payload.len) {
        return;
    }
    semi = StrCutLast(payload, ';', &params, &text);
    text = semi ? text : payload;
    if (StrContains(params, '=')) {
        if (VtKittyNotifyParam(params, STR("d=2"), true) || !text.len) {
            return;
        }
        if (VtKittyNotifyParam(params, STR("p=title"), false)) {
            VtOscNotify(vt, text, STR(""));
        } else {
            VtOscNotify(vt, STR(""), text);
        }
        return;
    }
    if (semi) {
        VtOscNotify(vt, params, text);
    } else {
        VtOscNotify(vt, STR(""), payload);
    }
}

static void
VtOsc777(vt_state *vt, str payload)
{
    str rest, title, body;

    if (!StrStartsWith(payload, STR("notify;"))) {
        return;
    }
    rest = StrDrop(payload, 7);
    if (StrCut(rest, ';', &title, &body)) {
        VtOscNotify(vt, title, body);
    } else {
        VtOscNotify(vt, STR(""), rest);
    }
}

static void
VtOsc52(vt_state *vt, str payload)
{
    str which, data;
    clipboards into;
    uint8_t *dec;
    size_t n;

    if (!StrCut(payload, ';', &which, &data)) {
        return;
    }
    if (StrEq(data, STR("?"))) {
        return;
    }
    into.clipboard = !which.len || StrContains(which, 'c');
    into.primary = StrContains(which, 'p') || StrContains(which, 's');
    if (!VtClipboardsAny(into)) {
        into.clipboard = true;
    }
    dec = SimdBase64DecodeAlloc(data, &n);
    if (!dec) {
        return;
    }
    VtOutboxSetClipboard(&vt->host, (char *)dec, n, into);
}

static void
VtOsc66(vt_state *vt, str payload)
{
    str params, text;

    if (!StrCut(payload, ';', &params, &text)) {
        return;
    }
    if (!text.len) {
        return;
    }
    if (VtUtf8Valid(text)) {
        for (size_t i = 0; i < text.len;) {
            uint32_t cp = 0;

            if ((uint8_t)text.ptr[i] < 0x80) {
                VtPrintCodepoint(vt, (uint8_t)text.ptr[i++]);
                continue;
            }
            SimdUtf8DecodeStep(text, &i, &cp);
            VtPrintCodepoint(vt, cp);
        }
    } else {
        for (size_t i = 0; i < text.len; i++) {
            VtPrintCodepoint(vt, (uint8_t)text.ptr[i]);
        }
    }
}

static void
VtOscDispatch(vt_state *vt, str bytes)
{
    size_t i = 2;
    uint16_t id = 0;
    bool have = false;
    str payload;

    if (bytes.len < 3 || bytes.ptr[0] != 0x1b || bytes.ptr[1] != ']') {
        return;
    }
    for (; i < bytes.len && bytes.ptr[i] >= '0' && bytes.ptr[i] <= '9'; i++) {
        have = true;
        id = (uint16_t)(id * 10 + (bytes.ptr[i] - '0'));
    }
    if (!have) {
        return;
    }
    if (i < bytes.len && bytes.ptr[i] == ';') {
        i++;
    }
    payload = VtCtlStringPayload(bytes, i);
    if (DEBUG_LIVE) {
        vt->debug.last_osc = id;
    }
    switch (id) {
    case 0:
    case 2: VtOutboxSetTitle(&vt->host, payload); break;
    case 4: VtOsc4(vt, payload, bytes); break;
    case 8: VtOsc8(vt, payload); break;
    case 9: VtOsc9(vt, payload); break;
    case 99: VtOsc99(vt, payload); break;
    case 777: VtOsc777(vt, payload); break;
    case 556:
        VtDebugApplyOsc(&vt->debug.overlay, payload);
        VtMarkDirtyAll(vt);
        break;
    case 176: VtOutboxSetAppId(&vt->host, payload); break;
    case 10:
    case 11:
    case 12:
    case 17:
    case 19: VtOscColor(vt, payload, bytes, (vt_dynamic)id); break;
    case 22: VtOutboxSetPointer(&vt->host, VtPointerNamed(StrTrimSet(payload, STR(" \t")))); break;
    case 52: VtOsc52(vt, payload); break;
    case 66: VtOsc66(vt, payload); break;
    case 104: VtOsc104(vt, payload); break;
    case 110:
    case 111:
    case 112:
    case 117:
    case 119: VtOscSetDynamic(vt, (vt_dynamic)(id - 100), NULL); break;
    default: break;
    }
}
