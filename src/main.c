#include "str.h"
#include "platform.h"
#include "simd.h"
#include "unicode.h"
#include "csi.h"
#include "grid.h"
#include "ring.h"
#include "graphics.h"
#include "vt.h"
#include "glyph_cache.h"
#include "glyph_atlas.h"
#include "font.h"
#include "config.h"
#include "draw.h"
#include "input.h"

#include "str.c"

#if defined(_WIN32)
#include "platform_win32.c"
#elif defined(__linux__)
#include "platform_linux.c"
#endif

#include "simd.c"
#include "unicode.c"
#include "csi.c"
#include "grid.c"
#include "ring.c"
#include "graphics.c"
#include "vt.c"
#include "glyph_cache.c"
#include "glyph_atlas.c"
#include "font.c"
#include "config.c"
#include "draw.c"
#include "input.c"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAIN_COLS     80
#define MAIN_ROWS     24
#define MAIN_CELL_W   8
#define MAIN_CELL_H   16
#define MAIN_HZ       60
#define MAIN_CLICK_MS 500
#define MAIN_WATCH_NS 250000000u
#define MAIN_TITLE    "Velocitty"

typedef struct {
    float    scale;
    float    size_px;
    uint32_t cell_w;
    uint32_t cell_h;
    float    baseline;
    uint32_t pad_px;
} main_metrics;

typedef struct {
    selection    sel;
    bool         dragging;
    bool         drag_moved;
    uint8_t      clicks;
    uint32_t     click_time;
    sel_point    click;
    mouse_button held;
    bool         link_hover;
} main_mouse;

typedef struct {
    const char        *title;
    const char        *class_name;
    const char        *cwd;
    const char *const *cmd;
} main_cli;

typedef enum {
    MAIN_READ_POLL,
    MAIN_READ_LAYOUT,
    MAIN_READ_RELOAD,
} main_read;

typedef struct {
    config          config;
    window          window;
    pty             pty;
    ring            ring;
    vt_state        vt;
    frame           frame;
    type_context    fonts;
    bool            has_fonts;
    main_metrics    metrics;
    desktop_display display;
    uint32_t        hz;
    bool            running;
    bool            need_draw;
    bool            need_layout;
    presenter       presenter;
    main_mouse      mouse;
} main_app;

static bool startup_enabled;
static unsigned startup_seen;

static void
MainStartupInit(void)
{
    char buf[SPAWN_PATH_MAX];
    str value;

    startup_enabled = PlatformEnvGet("VELOCITTY_STARTUP_TRACE", buf, sizeof buf, &value);
}

static void
MainStartupMark(startup_stage stage)
{
    static const char *const names[] = {
        [STARTUP_MAIN] = "main",   [STARTUP_CONFIG] = "config", [STARTUP_MONITOR] = "monitor",
        [STARTUP_FONTS] = "fonts", [STARTUP_WINDOW] = "window", [STARTUP_PTY] = "pty",
        [STARTUP_STATE] = "state", [STARTUP_KEY] = "key",       [STARTUP_FRAME] = "frame",
    };
    char line[64];
    int n;

    if (!startup_enabled || (startup_seen & 1u << stage)) {
        return;
    }
    startup_seen |= 1u << stage;
    n = snprintf(line, sizeof line, "startup %s %llu\n", names[stage], (unsigned long long)PlatformTime());
    fwrite(line, 1, (size_t)n, stderr);
}

static bool
MainValidScale(float scale)
{
    return scale >= DESKTOP_MIN_SCALE && scale <= DESKTOP_MAX_SCALE;
}

static uint32_t
MainScalePx(uint32_t v, float scale)
{
    float px = roundf((float)v * scale);

    return !v ? 0 : px < 1 ? 1 : (uint32_t)px;
}

/* Font sizes are CSS px (1/96 in) times the display scale. An unusable
   scale sizes things as 1 does. */
static main_metrics
MainMetricsOf(const config *c, float scale, type_context *fonts)
{
    float s = MainValidScale(scale) ? scale : 1;
    float size_px = c->font_size * (96 * s) / 72;
    main_metrics m = {
        .scale = scale,
        .size_px = size_px > 1 ? size_px : 1,
        .cell_w = MainScalePx(MAIN_CELL_W, s),
        .cell_h = MainScalePx(MAIN_CELL_H, s),
        .pad_px = MainScalePx(c->pad_px, s),
    };
    cell_metrics cell;

    m.baseline = DrawGlyphsOf(fonts, m.size_px).baseline;
    if (fonts && FontTypeCellMetrics(fonts, m.size_px, &cell)) {
        m.cell_w = cell.w;
        m.cell_h = cell.h;
    }
    return m;
}

static uint16_t
MainGridSpan(uint32_t px, uint32_t cell, uint32_t pad)
{
    uint32_t inner = px > 2 * pad ? px - 2 * pad : 0;
    uint32_t n = inner / (cell ? cell : 1);

    return (uint16_t)(n < 1 ? 1 : n > UINT16_MAX ? UINT16_MAX : n);
}

static dimensions
MainGridDims(uint32_t px_w, uint32_t px_h, const main_metrics *m)
{
    return (dimensions){
        .cols = MainGridSpan(px_w, m->cell_w, m->pad_px),
        .rows = MainGridSpan(px_h, m->cell_h, m->pad_px),
        .px_w = (uint16_t)(px_w < UINT16_MAX ? px_w : UINT16_MAX),
        .px_h = (uint16_t)(px_h < UINT16_MAX ? px_h : UINT16_MAX),
    };
}

static uint16_t
MainClampCell(int32_t px, uint32_t cell, uint16_t max_cells)
{
    uint32_t c;

    if (!max_cells || px < 0) {
        return 0;
    }
    c = (uint32_t)px / (cell ? cell : 1);
    return (uint16_t)(c < max_cells ? c : max_cells - 1u);
}

/* Neither a drag nor a multi-click sequence may span focus changes. */
static void
MainMouseReset(main_mouse *m)
{
    m->held = MOUSE_BUTTON_NONE;
    m->dragging = false;
    m->clicks = 0;
}

static sel_kind
MainMouseClick(main_mouse *m, sel_point p, uint32_t time)
{
    bool chained = m->clicks && p.col == m->click.col && p.row == m->click.row && time - m->click_time < MAIN_CLICK_MS;

    m->clicks = chained ? m->clicks % 3 + 1 : 1;
    m->click_time = time;
    m->click = p;
    return m->clicks == 2 ? SEL_WORD : m->clicks == 3 ? SEL_LINE : SEL_CELL;
}

static type_context *
MainFonts(main_app *a)
{
    return a->has_fonts ? &a->fonts : NULL;
}

static int
MainLoadFonts(type_context *t, const config *c)
{
    str names[CONFIG_MAX_FONT_FALLBACKS + 1];
    int rc = FontTypeInit(t, FontTypeDefaultOptions());

    if (rc) {
        return rc;
    }
    rc = FontSourceBind(t, ConfigFonts(c, names));
    if (rc) {
        FontTypeFree(t);
    }
    return rc;
}

static void
MainReportFonts(const config *c, const char *what)
{
    str family;

    if (!ConfigFamily(c, &family)) {
        family = STR(FONTSOURCE_DEFAULT_FAMILY);
    }
    PlatformDiagnosticsReport("no usable font for \"%.*s\"%s", (int)family.len, family.ptr, what);
}

static present_target
MainTarget(main_app *a)
{
    const framebuffer *fb = PlatformWindowFramebuffer(&a->window);

    return (present_target){ fb->pixels, fb->width, fb->height, fb->stride };
}

/* Linux asks the compositor, a socket round trip, only at layout and
   reload; elsewhere the window answers every time. */
static float
MainReadDisplay(main_app *a, main_read why)
{
#if defined(__linux__)
    if (why != MAIN_READ_POLL) {
        PlatformDesktopDisplayRefresh(&a->display, why == MAIN_READ_RELOAD);
    }
    a->hz = a->display.hz;
    return a->display.scale;
#else
    uint32_t rate = PlatformWindowRefreshRate(&a->window);

    (void)why;
    if (rate) {
        a->hz = rate;
    }
    return PlatformWindowScale(&a->window);
#endif
}

static int
MainSyncGrid(main_app *a)
{
    const framebuffer *fb = PlatformWindowFramebuffer(&a->window);
    dimensions next = MainGridDims(fb->width, fb->height, &a->metrics);

    VtSetPixelSize(&a->vt, a->metrics.cell_w, a->metrics.cell_h, fb->width, fb->height);
    if (next.cols != a->vt.cols || next.rows != a->vt.rows) {
        if (VtResize(&a->vt, next.cols, next.rows)) {
            return -1;
        }
        PlatformPtySetWinsize(&a->pty, next);
        DrawFrameInvalidate(&a->frame);
    }
    return DrawFrameFit(&a->frame, &a->vt);
}

static int
MainLayout(main_app *a)
{
    uint16_t cols = a->vt.cols, rows = a->vt.rows;
    uint32_t width = a->frame.width, height = a->frame.height;
    bool changed = false;
    float scale;

    if (!a->need_layout) {
        return 0;
    }
    scale = MainReadDisplay(a, MAIN_READ_LAYOUT);
    if (fabsf(scale - a->metrics.scale) > 0.01f) {
        a->metrics = MainMetricsOf(&a->config, scale, MainFonts(a));
        DrawFrameInvalidate(&a->frame);
        changed = true;
    }
    if (MainSyncGrid(a)) {
        return -1;
    }
    a->need_layout = false;
    if (changed || a->vt.cols != cols || a->vt.rows != rows || a->frame.width != width || a->frame.height != height) {
        a->need_draw = true;
    }
    return 0;
}

/* New fonts replace the old ones only once they load. */
static int
MainRebindFonts(main_app *a)
{
    static type_context next;

    if (!MainLoadFonts(&next, &a->config)) {
        if (a->has_fonts) {
            FontTypeFree(&a->fonts);
        }
        a->fonts = next;
        a->has_fonts = true;
    } else {
        MainReportFonts(&a->config, " after reload");
    }
    VtFeedText(&a->vt, PlatformDiagnosticsTake());
    a->metrics = MainMetricsOf(&a->config, MainReadDisplay(a, MAIN_READ_RELOAD), MainFonts(a));
    if (MainSyncGrid(a)) {
        return -1;
    }
    DrawFrameInvalidate(&a->frame);
    a->need_draw = true;
    a->need_layout = false;
    return 0;
}

static int
MainReload(main_app *a)
{
    a->config = ConfigLoad();
    VtApplyScheme(&a->vt, &a->config.scheme);
    return MainRebindFonts(a);
}

static void
MainPtyOut(void *ctx, str bytes)
{
    if (bytes.len) {
        PlatformPtyWrite(ctx, bytes);
    }
}

static void
MainFlushReply(main_app *a)
{
    MainPtyOut(&a->pty, VtTakeReply(&a->vt));
}

static void
MainCopyCstr(char *buf, size_t cap, str s)
{
    size_t n = s.len < cap - 1 ? s.len : cap - 1;

    if (n) {
        memcpy(buf, s.ptr, n);
    }
    buf[n] = 0;
}

static void
MainDrainHost(main_app *a)
{
    host_requests req = VtTakeHostRequests(&a->vt);
    char buf[256];

    if (req.title.ptr) {
        MainCopyCstr(buf, sizeof buf, req.title);
        PlatformWindowSetTitle(&a->window, buf);
    }
    if (req.pointer_changed) {
        PlatformWindowSetPointer(&a->window, req.pointer);
    }
    if (req.clipboard_set && req.clipboard_into.clipboard) {
        PlatformWindowSetClipboard(&a->window, req.clipboard_text);
    }
#if defined(__linux__)
    if (req.app_id.ptr) {
        MainCopyCstr(buf, 128, req.app_id);
        PlatformWindowSetClass(&a->window, buf);
    }
    if (req.clipboard_set && req.clipboard_into.primary) {
        PlatformWindowSetPrimary(&a->window, req.clipboard_text);
    }
    if (req.notification) {
        PlatformDesktopNotify(req.notification_title, req.notification_body);
    }
#endif
}

static void
MainFollowOutput(main_app *a)
{
    if (VtScrollOffset(&a->vt)) {
        VtViewBottom(&a->vt);
        a->need_draw = true;
    }
}

static void
MainClearSel(main_app *a)
{
    if (a->mouse.sel.on || a->mouse.dragging) {
        DrawSelClear(&a->mouse.sel);
        a->mouse.dragging = false;
        a->need_draw = true;
    }
}

static void
MainCopySel(main_app *a, void (*set)(window *w, str text))
{
    size_t len;
    char *text;

    if (!a->mouse.sel.on || !(text = DrawSelCopy(&a->vt, &a->mouse.sel, &len))) {
        return;
    }
    if (len) {
        set(&a->window, (str){ text, len });
    }
    free(text);
}

static bool
MainInside(main_app *a, int32_t x, int32_t y)
{
    const framebuffer *fb = PlatformWindowFramebuffer(&a->window);

    return x >= 0 && y >= 0 && (uint32_t)x < fb->width && (uint32_t)y < fb->height;
}

static sel_point
MainHit(main_app *a, int32_t x, int32_t y)
{
    present_origin o = DrawPresentOrigin(MainTarget(a), &a->frame);

    return (sel_point){
        .col = MainClampCell(x - (int32_t)o.x, a->metrics.cell_w, a->vt.cols),
        .row = MainClampCell(y - (int32_t)o.y, a->metrics.cell_h, a->vt.rows),
    };
}

static void
MainReportMouse(main_app *a, mouse_report r)
{
    present_origin o = DrawPresentOrigin(MainTarget(a), &a->frame);
    char buf[INPUT_BUF];

    MainPtyOut(&a->pty, InputMouse(InputModesOf(&a->vt), r, o.x, o.y, a->metrics.cell_w, a->metrics.cell_h, buf));
}

static bool
MainReporting(const main_app *a, key_mod mods)
{
    return a->vt.mouse != MOUSE_OFF && !mods.shift;
}

/* What a Ctrl-click on the cell opens. */
static bool
MainLinkTarget(main_app *a, sel_point p, char buf[URI_MAX_LEN], str *out)
{
    return DrawLinkTargetAt(&a->vt, p.col, p.row, buf, URI_MAX_LEN, out) && PlatformDesktopCanOpen(*out);
}

static void
MainSetLinkHover(main_app *a, bool on)
{
    if (on != a->mouse.link_hover) {
        a->mouse.link_hover = on;
        PlatformWindowSetPointer(&a->window, on ? CURSOR_SHAPE_HAND : VtPointer(&a->vt));
    }
}

static void
MainMouseDown(main_app *a, mouse_input m)
{
    char buf[URI_MAX_LEN];
    sel_kind kind;
    sel_point p;
    str uri;

    if (!MainInside(a, m.x, m.y)) {
        return;
    }
    if (MainReporting(a, m.mods)) {
        if (m.button != MOUSE_BUTTON_NONE) {
            a->mouse.held = m.button;
            MainReportMouse(a, (mouse_report){ InputButtonOf(m.button), true, false, m.x, m.y, m.mods });
        }
        return;
    }
    if (m.button == MOUSE_BUTTON_MIDDLE) {
        PlatformWindowRequestPaste(&a->window, CLIPBOARD_PRIMARY);
        return;
    }
    if (m.button != MOUSE_BUTTON_LEFT) {
        return;
    }
    p = MainHit(a, m.x, m.y);
    if (m.mods.ctrl && MainLinkTarget(a, p, buf, &uri)) {
        PlatformDesktopOpenLink(uri);
        return;
    }
    kind = MainMouseClick(&a->mouse, p, m.time);
    if (m.mods.shift && a->mouse.sel.on) {
        DrawSelDrag(&a->mouse.sel, &a->vt, p.col, p.row);
    } else {
        DrawSelGrab(&a->mouse.sel, &a->vt, p.col, p.row, kind);
    }
    a->mouse.dragging = true;
    a->mouse.drag_moved = kind != SEL_CELL;
    a->need_draw = true;
}

static void
MainMouseMove(main_app *a, mouse_input m)
{
    char buf[URI_MAX_LEN];
    selection prev;
    sel_point p;
    str uri;

    if (!a->mouse.dragging && !MainInside(a, m.x, m.y)) {
        MainSetLinkHover(a, false);
        return;
    }
    p = MainHit(a, m.x, m.y);
    MainSetLinkHover(a, m.mods.ctrl && !a->mouse.dragging && !MainReporting(a, m.mods) && MainLinkTarget(a, p, buf, &uri));
    if (!m.mods.shift &&
        (a->vt.mouse == MOUSE_ANY || (a->vt.mouse == MOUSE_DRAG && a->mouse.held != MOUSE_BUTTON_NONE))) {
        MainReportMouse(a, (mouse_report){ InputButtonOf(a->mouse.held), true, true, m.x, m.y, m.mods });
        return;
    }
    if (!a->mouse.dragging) {
        return;
    }
    if (p.col != a->mouse.click.col || p.row != a->mouse.click.row) {
        a->mouse.drag_moved = true;
    }
    prev = a->mouse.sel;
    DrawSelDrag(&a->mouse.sel, &a->vt, p.col, p.row);
    if (DrawSelPointIdx(prev.a, a->vt.cols) != DrawSelPointIdx(a->mouse.sel.a, a->vt.cols) ||
        DrawSelPointIdx(prev.b, a->vt.cols) != DrawSelPointIdx(a->mouse.sel.b, a->vt.cols)) {
        a->need_draw = true;
    }
}

static void
MainMouseUp(main_app *a, mouse_input m)
{
    sel_point p;

    if (MainReporting(a, m.mods) && m.button != MOUSE_BUTTON_NONE) {
        MainReportMouse(a, (mouse_report){ InputButtonOf(m.button), false, false, m.x, m.y, m.mods });
        if (a->mouse.held == m.button) {
            a->mouse.held = MOUSE_BUTTON_NONE;
        }
        return;
    }
    if (m.button != MOUSE_BUTTON_LEFT || !a->mouse.dragging) {
        return;
    }
    a->mouse.dragging = false;
    p = MainHit(a, m.x, m.y);
    DrawSelDrag(&a->mouse.sel, &a->vt, p.col, p.row);
    if (!a->mouse.drag_moved && a->mouse.sel.kind == SEL_CELL) {
        MainClearSel(a);
        return;
    }
#if defined(__linux__)
    MainCopySel(a, PlatformWindowSetPrimary);
#endif
    a->need_draw = true;
}

static void
MainMouseWheel(main_app *a, mouse_wheel w)
{
    int ticks = w.steps ? w.steps : 1;
    char buf[INPUT_BUF];

    if (a->vt.mouse != MOUSE_OFF) {
        for (int i = 0; i < ticks; i++) {
            MainReportMouse(a, (mouse_report){ w.up ? BUTTON_WHEEL_UP : BUTTON_WHEEL_DOWN, true, false, w.x, w.y, w.mods });
        }
    } else if (VtAltScreen(&a->vt)) {
        str bytes = InputKey(w.up ? KEY_ARROW_UP : KEY_ARROW_DOWN, w.mods, InputModesOf(&a->vt), 0, buf);

        for (int i = 0; i < ticks; i++) {
            MainPtyOut(&a->pty, bytes);
        }
    } else {
        VtViewScroll(&a->vt, w.up ? ticks : -ticks);
        a->need_draw = true;
    }
}

static void
MainFocus(main_app *a, bool on)
{
    MainMouseReset(&a->mouse);
    if (on) {
        a->need_layout = true;
    }
    if (a->vt.flags.focus_event) {
        MainPtyOut(&a->pty, on ? STR("\x1b[I") : STR("\x1b[O"));
    }
    VtSetVisible(&a->vt, on);
    MainFlushReply(a);
}

static void
MainDispatch(main_app *a, const event *ev)
{
    char buf[INPUT_BUF];
    str text;

    switch (ev->kind) {
    case EVENT_QUIT:
        a->running = false;
        break;
    case EVENT_RESIZE:
        MainClearSel(a);
        a->need_layout = true;
        a->need_draw = true;
        a->presenter.force = true;
        break;
    case EVENT_REDRAW:
        a->need_draw = true;
        a->presenter.force = true;
        break;
    case EVENT_FOCUS_GAINED:
        MainFocus(a, true);
        break;
    case EVENT_FOCUS_LOST:
        MainFocus(a, false);
        break;
    case EVENT_KEY_PRESS:
        MainStartupMark(STARTUP_KEY);
        MainFollowOutput(a);
        MainClearSel(a);
        MainPtyOut(&a->pty, InputKey(ev->key.key, ev->key.mods, InputModesOf(&a->vt), ev->key.cp, buf));
        break;
    case EVENT_TEXT_INPUT:
        MainStartupMark(STARTUP_KEY);
        text = StrCstr(ev->text);
        if (text.len) {
            MainFollowOutput(a);
            MainClearSel(a);
            InputText(&a->pty, MainPtyOut, text, InputModesOf(&a->vt));
        }
        break;
    case EVENT_MOUSE_DOWN:
        MainMouseDown(a, ev->mouse);
        break;
    case EVENT_MOUSE_UP:
        MainMouseUp(a, ev->mouse);
        break;
    case EVENT_MOUSE_MOVE:
        MainMouseMove(a, ev->mouse);
        break;
    case EVENT_MOUSE_WHEEL:
        MainMouseWheel(a, ev->wheel);
        break;
    case EVENT_COPY_REQUEST:
        MainCopySel(a, PlatformWindowSetClipboard);
        break;
    case EVENT_PASTE_REQUEST:
        PlatformWindowRequestPaste(&a->window, ev->paste_from);
        break;
    case EVENT_PASTE:
        MainFollowOutput(a);
        InputPaste(&a->pty, MainPtyOut, ev->paste, InputModesOf(&a->vt));
        break;
    }
}

static void
MainDrain(main_app *a)
{
    event ev;

    while (PlatformWindowPollEvent(&a->window, &ev)) {
        MainDispatch(a, &ev);
    }
}

static void
MainPump(void *ctx)
{
    main_app *a = ctx;

    MainDrain(a);
    PlatformPtyFlush(&a->pty);
}

static int
MainSourceRead(void *ctx, char *dest, size_t cap)
{
    main_app *a = ctx;

    return PlatformPtyRead(&a->pty, dest, cap);
}

static void
MainSourceWait(void *ctx, bool window_events, int timeout_ms)
{
    main_app *a = ctx;

    PlatformPtyWait(&a->pty, window_events ? &a->window : NULL, timeout_ms);
}

static void
MainDraw(main_app *a)
{
    glyphs g = { MainFonts(a), a->metrics.size_px, a->metrics.baseline };
    shown s;

    DrawFrame(&a->frame, &a->vt, g, a->mouse.sel);
    s = DrawPresenterUpdate(&a->presenter, MainTarget(a), &a->frame, DrawPadColor(&a->vt));
    if (s.kind == SHOWN_ALL) {
        PlatformWindowPresent(&a->window);
    } else if (s.kind == SHOWN_ROWS) {
        PlatformWindowPresentRect(&a->window, s.y, s.h);
    }
    MainStartupMark(STARTUP_FRAME);
    a->need_draw = false;
}

/* The IME candidate window follows the cursor cell. */
static void
MainPlaceIme(main_app *a, int32_t last[4])
{
    present_origin o = DrawPresentOrigin(MainTarget(a), &a->frame);
    cursor cur = VtCursorCell(&a->vt);
    int32_t at[4] = {
        (int32_t)(o.x + cur.col * a->metrics.cell_w),
        (int32_t)(o.y + cur.row * a->metrics.cell_h),
        (int32_t)a->metrics.cell_w,
        (int32_t)a->metrics.cell_h,
    };

    if (memcmp(at, last, sizeof at)) {
        memcpy(last, at, sizeof at);
        PlatformWindowSetTextInputRect(&a->window, at[0], at[1], at[2], at[3]);
    }
}

static int
MainRun(main_app *a)
{
    ring_source source = { a, MainSourceRead, MainSourceWait };
    ring_sink sink = VtSink(&a->vt);
    uint64_t stamp = ConfigWatchStamp();
    uint64_t last_watch = 0;
    uint32_t sync_hold = 0;
    uint8_t last_alpha = 255;
    int32_t last_ime[4] = { -1, -1, -1, -1 };
    bool reload = false, rebind = false;

    while (a->running) {
        ring_read_options options = { .pump_ctx = a, .pump = MainPump, .pump_floods = true };
        bool hangup, idle;
        uint64_t now;

#if defined(__linux__)
        PlatformDesktopReapNotifications();
        reload = PlatformDesktopTakeReloadSignal();
#endif
        MainDrain(a);
        if (!a->running) {
            break;
        }

        now = PlatformTime();
        if (now - last_watch >= MAIN_WATCH_NS) {
            last_watch = now;
            MainReadDisplay(a, MAIN_READ_POLL);
            reload = reload || ConfigWatchStamp() != stamp;
        }
        if (reload) {
            if (MainReload(a)) {
                return -1;
            }
            stamp = ConfigWatchStamp();
        } else if (rebind && MainRebindFonts(a)) {
            return -1;
        }
        reload = false;
        if (MainLayout(a)) {
            return -1;
        }

        options.hz = a->hz;
        hangup = RingReadSource(&a->ring, source, options, &sink) != 0;
        if (VtCollectImages(&a->vt)) {
            a->need_draw = true;
        }
        /* The pump may have handled a resize during the read. */
        if (MainLayout(a)) {
            return -1;
        }
        RingDrain(&a->ring, sink, DRAIN_FRAME);
        if (a->ring.fed) {
            a->ring.fed = false;
            a->need_draw = true;
        }
        MainDrainHost(a);
        if (a->vt.scheme.bg.a != last_alpha) {
            last_alpha = a->vt.scheme.bg.a;
            PlatformWindowSetOpacity(&a->window, last_alpha);
        }
        MainFlushReply(a);
        PlatformPtyFlush(&a->pty);

        /* A synchronized update holds the frame for at most a second. */
        idle = !a->need_draw;
        if (a->need_draw && a->vt.flags.sync_output && sync_hold < a->hz) {
            sync_hold++;
        } else if (a->need_draw) {
            MainDraw(a);
            MainPlaceIme(a, last_ime);
            sync_hold = 0;
        }

        rebind = FontSourceTick(idle);
        if (hangup) {
            a->running = false;
        }
    }
    return 0;
}

static int
MainOpen(main_app *a, const main_cli *cli)
{
    dimensions dims;
    uint32_t px_w, px_h;

    a->pty.fd = PLATFORM_HANDLE_INVALID;
    a->config = ConfigLoad();
    MainStartupMark(STARTUP_CONFIG);
#if defined(__linux__)
    a->display = PlatformDesktopDisplayInit();
#else
    a->display = (desktop_display){ .scale = 1, .hz = MAIN_HZ };
#endif
    a->hz = a->display.hz;
    MainStartupMark(STARTUP_MONITOR);

    a->has_fonts = !MainLoadFonts(&a->fonts, &a->config);
    if (!a->has_fonts) {
        MainReportFonts(&a->config, "; drawing without glyphs");
    }
    a->metrics = MainMetricsOf(&a->config, a->display.scale, MainFonts(a));
    MainStartupMark(STARTUP_FONTS);

    px_w = MAIN_COLS * a->metrics.cell_w + 2 * a->metrics.pad_px;
    px_h = MAIN_ROWS * a->metrics.cell_h + 2 * a->metrics.pad_px;
    if (PlatformWindowOpen(&a->window, cli->title, cli->class_name, px_w, px_h)) {
        PlatformDiagnosticsReport("cannot open a window");
        return -1;
    }
    MainStartupMark(STARTUP_WINDOW);
    px_w = PlatformWindowFramebuffer(&a->window)->width;
    px_h = PlatformWindowFramebuffer(&a->window)->height;
    dims = MainGridDims(px_w, px_h, &a->metrics);

    if (PlatformPtyOpen(&a->pty, dims, (spawn_options){ cli->cmd, cli->cwd, IDENTITY_TERM, IDENTITY_PROGRAM })) {
        PlatformDiagnosticsReport("cannot start the shell or command");
        return -1;
    }
    MainStartupMark(STARTUP_PTY);

    if (RingCreate(&a->ring, RING_DEFAULT_CAPACITY)) {
        return -1;
    }
    if (VtInit(&a->vt, dims.cols, dims.rows, VT_DEFAULT_SCROLLBACK)) {
        a->vt.styles = NULL;
        return -1;
    }
#if defined(_WIN32)
    /* ConPTY repaints its own screen, top-aligned, after every resize. */
    a->vt.grids[0].keep_top_on_grow = true;
#endif
    VtDecodeImagesInBackground(&a->vt);
    VtApplyScheme(&a->vt, &a->config.scheme);
    VtSetPixelSize(&a->vt, a->metrics.cell_w, a->metrics.cell_h, px_w, px_h);
    if (DrawFrameOf(&a->frame, &a->vt)) {
        return -1;
    }
    MainStartupMark(STARTUP_STATE);
    VtFeedText(&a->vt, PlatformDiagnosticsTake());
    a->presenter.force = true;
    a->need_draw = true;
    a->need_layout = true;
    a->running = true;
    return 0;
}

static void
MainClose(main_app *a)
{
    DrawFrameFree(&a->frame);
    if (a->vt.styles) {
        VtFree(&a->vt);
    }
    if (a->ring.storage) {
        RingDestroy(&a->ring);
    }
    PlatformPtyClose(&a->pty);
    PlatformWindowClose(&a->window);
    if (a->has_fonts) {
        FontTypeFree(&a->fonts);
    }
}

static const char *
MainOption(const char *arg, const char *name, int argc, char **argv, int *i)
{
    str key, value;

    if (StrCut(StrCstr(arg), '=', &key, &value) && StrEq(key, StrCstr(name))) {
        return value.ptr;
    }
    if (StrEq(StrCstr(arg), StrCstr(name)) && *i + 1 < argc) {
        return argv[++*i];
    }
    return NULL;
}

static main_cli
MainParseCli(int argc, char **argv)
{
    main_cli cli = { .title = MAIN_TITLE, .class_name = IDENTITY_PROGRAM };

    for (int i = 1; i < argc; i++) {
        const char *v;

        if (!strcmp(argv[i], "-e") || !strcmp(argv[i], "--")) {
            cli.cmd = i + 1 < argc ? (const char *const *)argv + i + 1 : NULL;
            break;
        } else if ((v = MainOption(argv[i], "--title", argc, argv, &i))) {
            cli.title = v;
        } else if ((v = MainOption(argv[i], "--class", argc, argv, &i))) {
            cli.class_name = v;
        } else if ((v = MainOption(argv[i], "--working-directory", argc, argv, &i))) {
            cli.cwd = v;
        }
    }
    return cli;
}

int
main(int argc, char **argv)
{
    static main_app a;
    main_cli cli = MainParseCli(argc, argv);
    int rc;

    MainStartupInit();
    MainStartupMark(STARTUP_MAIN);
#if defined(__linux__)
    PlatformDesktopInstallReloadSignal();
#endif
    if (!PlatformInit()) {
        return 1;
    }
    rc = MainOpen(&a, &cli) || MainRun(&a);
    MainClose(&a);
    PlatformQuit();
    return rc;
}
