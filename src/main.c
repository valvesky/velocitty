#include "num.h"
#include "str.h"
#include "platform.h"
#include "allocators.h"
#include "hashmap.h"
#include "simd.h"
#include "color.h"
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
#include "tabs.h"

#include "num.c"
#include "str.c"

#if defined(_WIN32)
#include "platform_win32.c"
#elif defined(__linux__)
#include "platform_linux.c"
#endif

#include "allocators.c"
#include "hashmap.c"
#include "color.c"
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
#include "tabs.c"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAIN_COLS     80
#define MAIN_ROWS     24
#define MAIN_CELL_W   8
#define MAIN_CELL_H   16
#define MAIN_HZ       60
#define MAIN_IDLE_HZ  30 /* How often to look at all that wakes nobody. */
#define MAIN_SYNC_NS  1000000000u
#define MAIN_SLACK_NS 1000000u /* Waits are in whole milliseconds, and end late. */
#define MAIN_CLICK_MS 500
#define MAIN_WATCH_NS 250000000u
#define MAIN_START_NS 2000000000u
#define MAIN_START_HZ 1000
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
    const char        *title;
    const char        *class_name;
    const char        *cwd;
    const char *const *cmd;
} main_cli;

typedef struct {
    tab    *tab;
    window *window;
} main_source;

typedef enum {
    MAIN_READ_POLL,
    MAIN_READ_LAYOUT,
    MAIN_READ_RELOAD,
} main_read;

typedef struct {
    main_cli        cli;
    config          config;
    config_shell    shell; /* The config's. */
    bool            has_shell;
    tab            *first; /* Started while the window opens. */
    window          window;
    tabs            tabs;
    tab            *reading;
    frame           frame;
    type_context   *fonts; /* NULL without any */
    arena           fonts_memory;
    main_metrics    metrics;
    desktop_display display;
    uint32_t        hz;
    bool            running;
    uint64_t        starting; /* When it began, 0 once the shell's first text is up. */
    bool            need_draw;
    bool            need_layout;
    bool            need_reload;
    bool            focused;
    presenter       presenter;
#if PLATFORM_HAS_SETTINGS
    config          offered; /* What the settings window started from. */
#endif
} main_app;

static const char *const startup_names[] = {
    [STARTUP_MAIN] = "main",   [STARTUP_CONFIG] = "config", [STARTUP_MONITOR] = "monitor",
    [STARTUP_FONTS] = "fonts", [STARTUP_WINDOW] = "window", [STARTUP_STATE] = "state",
    [STARTUP_FRAME] = "frame", [STARTUP_PTY] = "pty",       [STARTUP_KEY] = "key",
    [STARTUP_OUTPUT] = "output", [STARTUP_PROMPT] = "prompt",
};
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
    char line[64];
    int n;

    if (!startup_enabled || (__atomic_fetch_or(&startup_seen, 1u << stage, __ATOMIC_RELAXED) & 1u << stage)) {
        return;
    }
    n = stbsp_snprintf(line, sizeof line, "startup %s %llu\n", startup_names[stage], (unsigned long long)PlatformTime());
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
        .size_px = MAX(size_px, 1),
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

    assert(cell);
    return (uint16_t)CLAMP(inner / cell, 1, UINT16_MAX);
}

static dimensions
MainGridDims(uint32_t px_w, uint32_t px_h, const main_metrics *m)
{
    return (dimensions){
        .cols = MainGridSpan(px_w, m->cell_w, m->pad_px),
        .rows = MainGridSpan(px_h, m->cell_h, m->pad_px),
        .px_w = (uint16_t)MIN(px_w, UINT16_MAX),
        .px_h = (uint16_t)MIN(px_h, UINT16_MAX),
    };
}

static uint16_t
MainClampCell(int32_t px, uint32_t cell, uint16_t cells)
{
    assert(cell && cells);
    return (uint16_t)MIN((uint32_t)MAX(px, 0) / cell, cells - 1u);
}

static sel_kind
MainMouseClick(tab_mouse *m, sel_point p, uint32_t time)
{
    bool chained = m->clicks && p.col == m->click.col && p.row == m->click.row && time - m->click_time < MAIN_CLICK_MS;

    m->clicks = chained ? m->clicks % 3 + 1 : 1;
    m->click_time = time;
    m->click = p;
    return m->clicks == 2 ? SEL_WORD : m->clicks == 3 ? SEL_LINE : SEL_CELL;
}

/* The config's fonts instead of those there, which stay if it has none. */
static bool
MainLoadFonts(main_app *a)
{
    str names[CONFIG_MAX_FONT_FALLBACKS + 1];
    arena memory = { .size = TYPE_RESERVE };
    type_context *next = FontTypePlaceInMemory(FontTypeDefaultOptions(), &memory);

    if (FontSourceBind(next, ConfigFonts(&a->config, names))) {
        ArenaRelease(&memory);
        return false;
    }
    ArenaRelease(&a->fonts_memory);
    a->fonts_memory = memory;
    a->fonts = next;
    return true;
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

static void
MainSyncGrid(main_app *a)
{
    const framebuffer *fb = PlatformWindowFramebuffer(&a->window);
    dimensions next = MainGridDims(fb->width, fb->height, &a->metrics);

    VtSetPixelSize(a->tabs.shown->vt, a->metrics.cell_w, a->metrics.cell_h, fb->width, fb->height);
    if (next.cols != a->tabs.shown->vt->cols || next.rows != a->tabs.shown->vt->rows) {
        VtResize(a->tabs.shown->vt, next.cols, next.rows);
        PlatformPtySetWinsize(&a->tabs.shown->pty, next);
        DrawSelClear(&a->tabs.shown->mouse.sel);
        DrawFrameInvalidate(&a->frame);
    }
    DrawFrameFit(&a->frame, a->tabs.shown->vt);
}

static void
MainLayout(main_app *a)
{
    uint16_t cols = a->tabs.shown->vt->cols, rows = a->tabs.shown->vt->rows;
    uint32_t width = a->frame.width, height = a->frame.height;
    bool changed = false;
    float scale;

    if (!a->need_layout) {
        return;
    }
    scale = MainReadDisplay(a, MAIN_READ_LAYOUT);
    if (fabsf(scale - a->metrics.scale) > 0.01f) {
        a->metrics = MainMetricsOf(&a->config, scale, a->fonts);
        DrawFrameInvalidate(&a->frame);
        changed = true;
    }
    MainSyncGrid(a);
    a->need_layout = false;
    if (changed || a->tabs.shown->vt->cols != cols || a->tabs.shown->vt->rows != rows || a->frame.width != width || a->frame.height != height) {
        a->need_draw = true;
    }
}

static void
MainRebindFonts(main_app *a)
{
    if (!MainLoadFonts(a)) {
        MainReportFonts(&a->config, " after reload");
    }
    VtFeedText(a->tabs.shown->vt, PlatformDiagnosticsTake());
    a->metrics = MainMetricsOf(&a->config, MainReadDisplay(a, MAIN_READ_RELOAD), a->fonts);
    MainSyncGrid(a);
    DrawFrameInvalidate(&a->frame);
    a->need_draw = true;
    a->need_layout = false;
}

/* The command of new tabs. NULL is the platform's shell. */
static const char *const *
MainShell(const main_app *a)
{
    return a->cli.cmd ? a->cli.cmd : a->has_shell ? a->shell.argv : NULL;
}

static void
MainShowTitles(main_app *a)
{
#if PLATFORM_HAS_TABS
    TabsDraw(&a->window);
#endif
    PlatformWindowSetTitle(&a->window, a->tabs.shown->title);
}

/* Show the names that have turned up. */
static void
MainNames(main_app *a, bool wait)
{
    bool found = false;

    for (int i = 0; i < a->tabs.count; i++) {
        found |= TabNamed(&a->window, a->tabs.list[i], wait);
    }
    if (found) {
        MainShowTitles(a);
    }
}

static void
MainReload(main_app *a)
{
    MainNames(a, true); /* That reads the shell. */
    a->config = ConfigLoad();
    a->has_shell = ConfigShell(&a->config, &a->shell);
    for (int i = 0; i < a->tabs.count; i++) {
        VtApplyScheme(a->tabs.list[i]->vt, &a->config.scheme);
    }
    MainRebindFonts(a);
}


static void
MainPtyOut(void *ctx, str bytes)
{
    if (bytes.len) {
        PlatformPtyWrite(ctx, bytes);
    }
}

static void
MainCopyCstr(char *buf, size_t cap, str s)
{
    size_t n = StrTakeUtf8(s, cap - 1).len;

    if (n) {
        memcpy(buf, s.ptr, n);
    }
    buf[n] = 0;
}


static void
MainDrainHost(main_app *a, tab *t)
{
    host_requests req = VtTakeHostRequests(t->vt);
#if defined(__linux__)
    char buf[128];
#endif

    if (req.title.ptr) {
        TabNamed(&a->window, t, true);
        TabSetTitle(t, req.title);
        MainShowTitles(a);
    }
    if (req.pointer_changed && t == a->tabs.shown) {
        PlatformWindowSetPointer(&a->window, req.pointer);
    }
    if (req.clipboard_set && req.clipboard_into.clipboard) {
        PlatformWindowSetClipboard(&a->window, req.clipboard_text);
    }
#if defined(__linux__)
    if (req.app_id.ptr) {
        MainCopyCstr(buf, sizeof buf, req.app_id);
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
    if (VtScrollOffset(a->tabs.shown->vt)) {
        VtViewBottom(a->tabs.shown->vt);
        a->need_draw = true;
    }
}

static void
MainClearSel(main_app *a)
{
    if (a->tabs.shown->mouse.sel.on || a->tabs.shown->mouse.dragging) {
        DrawSelClear(&a->tabs.shown->mouse.sel);
        a->tabs.shown->mouse.dragging = false;
        a->need_draw = true;
    }
}

static void
MainCopySel(main_app *a, void (*set)(window *w, str text))
{
    const tab *t = a->tabs.shown;
    str_buf text = { 0 };

    if (DrawSelCopy(t->vt, &t->mouse.sel, &text) && text.len) {
        set(&a->window, StrBufView(&text));
    }
    ArenaRelease(&text.memory);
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
        .col = MainClampCell(x - (int32_t)o.x, a->metrics.cell_w, a->tabs.shown->vt->cols),
        .row = MainClampCell(y - (int32_t)o.y, a->metrics.cell_h, a->tabs.shown->vt->rows),
    };
}

static void
MainReportMouse(main_app *a, mouse_report r)
{
    present_origin o = DrawPresentOrigin(MainTarget(a), &a->frame);
    char buf[INPUT_BUF];

    MainPtyOut(&a->tabs.shown->pty, InputMouse(InputModesOf(a->tabs.shown->vt), r, o.x, o.y, a->metrics.cell_w, a->metrics.cell_h, buf));
}

static bool
MainReporting(const main_app *a, key_mod mods)
{
    return a->tabs.shown->vt->mouse != MOUSE_OFF && !mods.shift;
}

/* What a Ctrl-click on the cell opens. */
static bool
MainLinkTarget(main_app *a, sel_point p, char buf[URI_MAX_LEN], str *out)
{
    return DrawLinkTargetAt(a->tabs.shown->vt, p.col, p.row, buf, URI_MAX_LEN, out) && PlatformDesktopCanOpen(*out);
}

static void
MainSetLinkHover(main_app *a, bool on)
{
    if (on != a->tabs.shown->mouse.link_hover) {
        a->tabs.shown->mouse.link_hover = on;
        PlatformWindowSetPointer(&a->window, on ? CURSOR_SHAPE_HAND : VtPointer(a->tabs.shown->vt));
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
            a->tabs.shown->mouse.held = m.button;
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
    kind = MainMouseClick(&a->tabs.shown->mouse, p, m.time);
    if (m.mods.shift && a->tabs.shown->mouse.sel.on) {
        DrawSelDrag(&a->tabs.shown->mouse.sel, a->tabs.shown->vt, p.col, p.row);
    } else {
        DrawSelGrab(&a->tabs.shown->mouse.sel, a->tabs.shown->vt, p.col, p.row, kind);
    }
    a->tabs.shown->mouse.dragging = true;
    a->tabs.shown->mouse.drag_moved = kind != SEL_CELL;
    a->need_draw = true;
}

static void
MainMouseMove(main_app *a, mouse_input m)
{
    char buf[URI_MAX_LEN];
    selection prev;
    sel_point p;
    str uri;

    if (!a->tabs.shown->mouse.dragging && !MainInside(a, m.x, m.y)) {
        MainSetLinkHover(a, false);
        return;
    }
    p = MainHit(a, m.x, m.y);
    MainSetLinkHover(a, m.mods.ctrl && !a->tabs.shown->mouse.dragging && !MainReporting(a, m.mods) && MainLinkTarget(a, p, buf, &uri));
    if (!m.mods.shift &&
        (a->tabs.shown->vt->mouse == MOUSE_ANY || (a->tabs.shown->vt->mouse == MOUSE_DRAG && a->tabs.shown->mouse.held != MOUSE_BUTTON_NONE))) {
        MainReportMouse(a, (mouse_report){ InputButtonOf(a->tabs.shown->mouse.held), true, true, m.x, m.y, m.mods });
        return;
    }
    if (!a->tabs.shown->mouse.dragging) {
        return;
    }
    if (p.col != a->tabs.shown->mouse.click.col || p.row != a->tabs.shown->mouse.click.row) {
        a->tabs.shown->mouse.drag_moved = true;
    }
    prev = a->tabs.shown->mouse.sel;
    DrawSelDrag(&a->tabs.shown->mouse.sel, a->tabs.shown->vt, p.col, p.row);
    if (DrawSelPointIdx(prev.a, a->tabs.shown->vt->cols) != DrawSelPointIdx(a->tabs.shown->mouse.sel.a, a->tabs.shown->vt->cols) ||
        DrawSelPointIdx(prev.b, a->tabs.shown->vt->cols) != DrawSelPointIdx(a->tabs.shown->mouse.sel.b, a->tabs.shown->vt->cols)) {
        a->need_draw = true;
    }
}

static void
MainMouseUp(main_app *a, mouse_input m)
{
    sel_point p;

    if (MainReporting(a, m.mods) && m.button != MOUSE_BUTTON_NONE) {
        MainReportMouse(a, (mouse_report){ InputButtonOf(m.button), false, false, m.x, m.y, m.mods });
        if (a->tabs.shown->mouse.held == m.button) {
            a->tabs.shown->mouse.held = MOUSE_BUTTON_NONE;
        }
        return;
    }
    if (m.button != MOUSE_BUTTON_LEFT || !a->tabs.shown->mouse.dragging) {
        return;
    }
    a->tabs.shown->mouse.dragging = false;
    p = MainHit(a, m.x, m.y);
    DrawSelDrag(&a->tabs.shown->mouse.sel, a->tabs.shown->vt, p.col, p.row);
    if (!a->tabs.shown->mouse.drag_moved && a->tabs.shown->mouse.sel.kind == SEL_CELL) {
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
    int lines = ticks * (w.lines == WHEEL_PAGE ? a->tabs.shown->vt->rows : w.lines);
    char buf[INPUT_BUF];

    if (a->tabs.shown->vt->mouse != MOUSE_OFF) {
        for (int i = 0; i < ticks; i++) {
            MainReportMouse(a, (mouse_report){ w.up ? BUTTON_WHEEL_UP : BUTTON_WHEEL_DOWN, true, false, w.x, w.y, w.mods });
        }
    } else if (VtAltScreen(a->tabs.shown->vt)) {
        str bytes = InputKey(w.up ? KEY_ARROW_UP : KEY_ARROW_DOWN, w.mods, InputModesOf(a->tabs.shown->vt), 0, buf);

        for (int i = 0; i < lines; i++) {
            MainPtyOut(&a->tabs.shown->pty, bytes);
        }
    } else {
        VtViewScroll(a->tabs.shown->vt, w.up ? lines : -lines);
        a->need_draw = true;
    }
}

static void
MainFocus(main_app *a, bool on)
{
    a->focused = on;
    if (on) {
        a->need_layout = true;
    }
    TabFocus(a->tabs.shown, on);
}

static tab_options
MainTabOptions(const main_app *a, const char *const *cmd, dimensions dims)
{
    return (tab_options){
        .cmd = cmd,
        .cwd = a->cli.cwd,
        .title = PLATFORM_HAS_TABS && !strcmp(a->cli.title, MAIN_TITLE) ? NULL : a->cli.title,
        .dims = dims,
        .cell_w = a->metrics.cell_w,
        .cell_h = a->metrics.cell_h,
        .scrollback = a->config.scrollback,
        .scheme = &a->config.scheme,
    };
}

static dimensions
MainWindowDims(main_app *a)
{
    const framebuffer *fb = PlatformWindowFramebuffer(&a->window);

    return MainGridDims(fb->width, fb->height, &a->metrics);
}

/* A shell in the config that does not start is a mistake in there. Say so,
   and start the platform's: without any, there would be no terminal to say
   it in, or to mend it from. */
static int
MainTabOpened(main_app *a, tab *t)
{
    if (!TabOpened(t)) {
        return 0;
    }
    if (!a->has_shell || t->how.cmd != a->shell.argv) {
        return -1;
    }
    PlatformDiagnosticsReport("the shell in the config is not used: %s", a->config.shell);
    return TabRetry(t, NULL);
}

/* Start a shell in a new last tab, not yet on screen. */
static tab *
MainTabOpen(main_app *a, const char *const *cmd)
{
    tab_options options = MainTabOptions(a, cmd, MainWindowDims(a));
    tab *t = a->tabs.count < PLATFORM_MAX_TABS ? TabStart(&options) : NULL;

    if (!t) {
        return NULL;
    }
    if (MainTabOpened(a, t)) {
        TabClose(t);
        return NULL;
    }
    MainStartupMark(STARTUP_PTY);
    if (TabsAdd(&a->window, t, &options)) {
        return NULL;
    }
    TabName(&a->window, t);
    TabNamed(&a->window, t, true);
    return t;
}

#if PLATFORM_HAS_TABS
static void
MainTabShow(main_app *a, tab *t)
{

    if (t != a->tabs.shown) {
        MainSetLinkHover(a, false);
        if (a->focused) {
            TabFocus(a->tabs.shown, false);
        }
        a->tabs.shown = t;
        TabFocus(t, a->focused);
        PlatformWindowSetPointer(&a->window, VtPointer(t->vt));
        DrawFrameInvalidate(&a->frame);
        a->presenter.force = true;
        a->need_layout = true;
        a->need_draw = true;
    }
    MainShowTitles(a);
}

static void
MainTabNew(main_app *a, const char *const *cmd)
{
    tab *t = MainTabOpen(a, cmd);

    if (t) {
        MainTabShow(a, t);
    }
    VtFeedText(a->tabs.shown->vt, PlatformDiagnosticsTake());
    a->need_draw = true;
}

static void
MainTabEvent(main_app *a, const event *ev)
{
    tab *t = ev->kind == EVENT_TAB_CLOSE && ev->tab.at < 0 ? a->tabs.shown : TabsAt(&a->tabs, ev->tab.at);
    int n = a->tabs.count, picked;

    MainNames(a, true); /* The shells are looked up once at a time. */
    switch (ev->kind) {
    case EVENT_TAB_NEW:
        MainTabNew(a, MainShell(a));
        break;
    case EVENT_TAB_PICK:
        picked = PlatformWindowPickShell(&a->window, TabsRect(&a->window, (tab_part){ TAB_PART_NEW, 0 }));
        if (picked >= 0) {
            MainTabNew(a, PlatformShellArgv(picked));
        }
        break;
    case EVENT_TAB_CLOSE:
        if (t) {
            t->closing = true;
        }
        break;
    case EVENT_TAB_SELECT:
        if (t) {
            MainTabShow(a, t);
        }
        break;
    case EVENT_TAB_CYCLE:
        MainTabShow(a, a->tabs.list[(TabsIndex(&a->tabs, a->tabs.shown) + ev->tab.step + n) % n]);
        break;
    default:
        break;
    }
}
#endif

#if PLATFORM_HAS_SETTINGS
static void
MainSettingsOpen(main_app *a)
{
    settings s;

    MainNames(a, true); /* The shells are looked up once at a time. */
    ConfigToSettings(&a->config, &s);
    if (PlatformWindowOpenSettings(&a->window, &s)) {
        a->offered = a->config;
    }
}

/* The file has the settings: save them there, and load it again. That also
   shows what went wrong, if it did. */
static void
MainSettingsApply(main_app *a, const settings *s)
{
    config next;

    ConfigFromSettings(&a->offered, s, &next);
    if (ConfigSave(&a->offered, &next)) {
        a->offered = next;
    }
    a->need_reload = true;
}
#endif

/* Drop the tabs that are done. The window goes with the last one. */
static void
MainReapTabs(main_app *a)
{
    tab *next = TabsSurvivor(&a->tabs);
    int n = a->tabs.count;

    if (!next) {
        a->running = false;
        return;
    }
#if PLATFORM_HAS_TABS
    if (next != a->tabs.shown) {
        MainTabShow(a, next);
    }
#endif
    TabsSweep(&a->window);
    if (a->tabs.count != n) {
        MainShowTitles(a);
    }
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
        MainPtyOut(&a->tabs.shown->pty, InputKeyEvent(&ev->key, InputModesOf(a->tabs.shown->vt), buf));
        break;
    case EVENT_TEXT_INPUT:
        MainStartupMark(STARTUP_KEY);
        text = StrCstr(ev->text);
        if (text.len) {
            MainFollowOutput(a);
            MainClearSel(a);
            InputText(&a->tabs.shown->pty, MainPtyOut, text, InputModesOf(a->tabs.shown->vt));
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
        InputPaste(&a->tabs.shown->pty, MainPtyOut, ev->paste, InputModesOf(a->tabs.shown->vt));
        break;
#if PLATFORM_HAS_TABS
    case EVENT_TAB_NEW:
    case EVENT_TAB_PICK:
    case EVENT_TAB_CLOSE:
    case EVENT_TAB_SELECT:
    case EVENT_TAB_CYCLE:
        MainTabEvent(a, ev);
        break;
#endif
#if PLATFORM_HAS_SETTINGS
    case EVENT_SETTINGS_OPEN:
        MainSettingsOpen(a);
        break;
    case EVENT_SETTINGS_APPLY:
        MainSettingsApply(a, ev->settings);
        break;
#endif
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

static bool
MainPump(void *ctx)
{
    main_app *a = ctx;

    MainDrain(a);
    PlatformPtyFlush(&a->tabs.shown->pty);
    return a->need_draw || a->need_layout || !a->running;
}

static bool
MainAnswer(void *ctx)
{
    main_app *a = ctx;

    TabFlushReply(a->reading);
    PlatformPtyFlush(&a->reading->pty);
    return !a->reading->vt->flags.sync_output;
}

/* The event pump may put another tab on screen during a read, so a read
   keeps to the tab it began with. */
static int
MainSourceRead(void *ctx, char *dest, size_t cap)
{
    main_source *s = ctx;

    return PlatformPtyRead(&s->tab->pty, dest, cap);
}

static void
MainSourceWait(void *ctx, bool window_events, int timeout_ms)
{
    main_source *s = ctx;

    PlatformPtyWait(&s->tab->pty, window_events ? s->window : NULL, timeout_ms);
}

static void
MainServeBackground(main_app *a)
{
    for (int i = 0; i < a->tabs.count; i++) {
        tab *t = a->tabs.list[i];

        if (t != a->tabs.shown && !t->closing) {
            TabServe(t);
            MainDrainHost(a, t);
            TabFlushReply(t);
        }
    }
}

static void
MainDraw(main_app *a)
{
    glyphs g = { a->fonts, a->metrics.size_px, a->metrics.baseline };
    shown s;

    DrawFrame(&a->frame, a->tabs.shown->vt, g, a->tabs.shown->mouse.sel);
#if PLATFORM_HAS_TABS
    TabsSetColor(&a->window, DrawPadColor(a->tabs.shown->vt));
#endif
#if PLATFORM_HAS_PICTURE
    present_origin o = DrawPresentOrigin(MainTarget(a), &a->frame);

    a->window.picture = (picture){ a->frame.pixels, a->frame.width, o.x, o.y, o.w, o.h, DrawPadColor(a->tabs.shown->vt) };
#endif
    s = DrawPresenterUpdate(&a->presenter, MainTarget(a), &a->frame, DrawPadColor(a->tabs.shown->vt));
    if (s.kind == SHOWN_ALL) {
        PlatformWindowPresent(&a->window);
    } else if (s.kind == SHOWN_ROWS) {
        PlatformWindowPresentRect(&a->window, s.y, s.h);
    }
    a->need_draw = false;
}

/* The shell's prompt may be on screen: some text is. */
static bool
MainHasText(const main_app *a)
{
    const vt_state *vt = a->tabs.shown->vt;

    for (uint16_t row = 0; row < vt->rows; row++) {
        for (uint16_t col = 0; col < vt->cols; col++) {
            uint32_t cp = VtCell(vt, row, col).codepoint;

            if (cp && cp != ' ') {
                return true;
            }
        }
    }
    return false;
}

/* The IME candidate window follows the cursor cell. */
static void
MainPlaceIme(main_app *a, int32_t last[4])
{
    present_origin o = DrawPresentOrigin(MainTarget(a), &a->frame);
    cursor cur = VtCursorCell(a->tabs.shown->vt);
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
    uint64_t stamp = ConfigWatchStamp();
    uint64_t last_watch = PlatformTime();
    uint64_t drawn = 0, sync_since = 0;
    uint8_t last_alpha = 255;
    uint32_t last_bg = 0;
    int32_t last_ime[4] = { -1, -1, -1, -1 };
    bool reload = false, rebind = false;

    while (a->running) {
        ring_read_options options = { .pump_ctx = a, .pump = MainPump, .answer = MainAnswer, .pump_floods = true, .interactive = true };
        main_source from = { a->tabs.shown, &a->window };
        ring_source source = { &from, MainSourceRead, MainSourceWait };
        bool idle;
        uint64_t now;
        ring_sink sink;

#if defined(__linux__)
        PlatformDesktopReapNotifications();
        reload = PlatformDesktopTakeReloadSignal();
#endif
        MainDrain(a);
        MainNames(a, false);
        MainReapTabs(a);
        if (!a->running) {
            break;
        }

        now = PlatformTime();
        if (now - last_watch >= MAIN_WATCH_NS) {
            last_watch = now;
            MainReadDisplay(a, MAIN_READ_POLL);
            reload = reload || ConfigWatchStamp() != stamp;
        }
        if (reload || a->need_reload) {
            a->need_reload = false;
            MainReload(a);
            stamp = ConfigWatchStamp();
        } else if (rebind) {
            MainRebindFonts(a);
        }
        reload = false;
        MainLayout(a);

        /* The prompt is waited for: draw it as it comes, not a frame later. */
        if (a->starting && now - a->starting > MAIN_START_NS) {
            a->starting = 0;
        }
        options.hz = a->starting ? MAIN_START_HZ : MAIN_IDLE_HZ;
        options.due = a->starting ? 0 : drawn + 1000000000u / a->hz - MAIN_SLACK_NS;
        options.wanted = a->need_draw && !a->tabs.shown->vt->flags.sync_output;
        from.tab = a->reading = a->tabs.shown;
        sink = VtSink(from.tab->vt);
        if (RingReadSource(from.tab->ring, source, options, &sink)) {
            from.tab->closing = true;
        }
        if (VtCollectImages(from.tab->vt)) {
            a->need_draw = true;
        }
        /* The pump may have handled a resize during the read. */
        MainLayout(a);
        RingDrain(from.tab->ring, sink, DRAIN_FRAME);
        if (from.tab->ring->fed) {
            from.tab->ring->fed = false;
            a->need_draw = true;
            MainStartupMark(STARTUP_OUTPUT);
        }
        MainDrainHost(a, from.tab);
        {
            uint8_t alpha = a->tabs.shown->vt->scheme.bg.a;
            uint32_t bg = DrawPadColor(a->tabs.shown->vt) & 0xFFFFFF;

            if (alpha != last_alpha || bg != last_bg) {
                last_alpha = alpha;
                last_bg = bg;
                PlatformWindowSetOpacity(&a->window, alpha, bg);
            }
        }
        TabFlushReply(from.tab);
        PlatformPtyFlush(&from.tab->pty);
        MainServeBackground(a);

        /* A synchronized update holds the frame for at most a second. */
        idle = !a->need_draw;
        now = PlatformTime();
        if (a->need_draw && a->tabs.shown->vt->flags.sync_output && (!sync_since || now - sync_since < MAIN_SYNC_NS)) {
            sync_since = sync_since ? sync_since : now;
        } else if (a->need_draw && now >= options.due) {
            drawn = now;
            MainDraw(a);
            MainStartupMark(STARTUP_FRAME);
            if (a->starting && MainHasText(a)) {
                a->starting = 0;
                MainStartupMark(STARTUP_PROMPT);
            }
            MainPlaceIme(a, last_ime);
            sync_since = 0;
        }

        rebind = FontSourceTick(idle);
    }
    return 0;
}

static void
MainLoad(void *ctx)
{
    main_app *a = ctx;

    a->config = ConfigLoad();
    a->has_shell = ConfigShell(&a->config, &a->shell);
    MainStartupMark(STARTUP_CONFIG);
#if PLATFORM_LATE_SHOW
    {
        tab_options options = MainTabOptions(a, MainShell(a), (dimensions){ .cols = MAIN_COLS, .rows = MAIN_ROWS });

        a->first = TabStart(&options);
    }
#endif
#if defined(__linux__)
    a->display = PlatformDesktopDisplayInit();
#else
    a->display = (desktop_display){ .scale = PlatformWindowScale(NULL), .hz = MAIN_HZ };
#endif
    a->hz = a->display.hz;
    MainStartupMark(STARTUP_MONITOR);

    if (!MainLoadFonts(a)) {
        MainReportFonts(&a->config, "; drawing without glyphs");
    }
    a->metrics = MainMetricsOf(&a->config, a->display.scale, a->fonts);
    MainStartupMark(STARTUP_FONTS);
}

static uint32_t
MainOpenWidth(const main_app *a)
{
    return MAIN_COLS * a->metrics.cell_w + 2 * a->metrics.pad_px;
}

static uint32_t
MainOpenHeight(const main_app *a)
{
    return MAIN_ROWS * a->metrics.cell_h + 2 * a->metrics.pad_px;
}

#if PLATFORM_LATE_SHOW
/* Open the window while the config loads, and with it the shell and the fonts. */
static int
MainOpenTab(main_app *a)
{
    platform_thread load = { 0 };
    tab_options options;
    tab *t;
    bool loading = PlatformThreadStart(&load, MainLoad, a);
    int rc = PlatformWindowOpen(&a->window, a->cli.title, a->cli.class_name, 0, 0);

    PlatformThreadJoin(&load);
    if (!loading) {
        MainLoad(a);
    }
    t = a->first;
    if (!rc) {
        float scale = PlatformWindowScale(&a->window);

        if (scale != a->metrics.scale) {
            a->metrics = MainMetricsOf(&a->config, scale, a->fonts);
        }
        rc = PlatformWindowFit(&a->window, MainOpenWidth(a), MainOpenHeight(a));
    }
    if (rc) {
        PlatformDiagnosticsReport("cannot open a window");
    }
    MainStartupMark(STARTUP_WINDOW);
    if (rc || !t) {
        if (t) {
            TabClose(t);
        }
        return -1;
    }
    options = MainTabOptions(a, MainShell(a), MainWindowDims(a));
    if (TabsAdd(&a->window, t, &options)) {
        return -1;
    }
    a->tabs.shown = t;
    a->tabs.color = DrawPadColor(t->vt) & 0xFFFFFF;
    return 0;
}

static void
MainShown(void *ctx)
{
    main_app *a = ctx;

    MainStartupMark(STARTUP_FRAME);
    TabName(&a->window, a->tabs.shown);
}

static int
MainShow(main_app *a)
{
    MainDraw(a);
    PlatformWindowShow(&a->window, MainShown, a);
    if (MainTabOpened(a, a->tabs.shown)) {
        return -1;
    }
    if (a->tabs.shown->how.cmd != MainShell(a)) { /* It took another shell. */
        TabName(&a->window, a->tabs.shown);
        VtFeedText(a->tabs.shown->vt, PlatformDiagnosticsTake());
    }
    MainStartupMark(STARTUP_PTY);
    return 0;
}
#else
static int
MainOpenTab(main_app *a)
{
    MainLoad(a);
    if (PlatformWindowOpen(&a->window, a->cli.title, a->cli.class_name, MainOpenWidth(a), MainOpenHeight(a))) {
        PlatformDiagnosticsReport("cannot open a window");
        return -1;
    }
    MainStartupMark(STARTUP_WINDOW);
    a->tabs.shown = MainTabOpen(a, MainShell(a));
    if (!a->tabs.shown) {
        return -1;
    }
    MainShowTitles(a);
    return 0;
}

static int
MainShow(main_app *a)
{
    (void)a;
    return 0;
}
#endif

static int
MainOpen(main_app *a, const main_cli *cli)
{
    a->cli = *cli;
    a->window.tabs = &a->tabs;
    a->starting = PlatformTime();
    if (MainOpenTab(a)) {
        return -1;
    }
    DrawFrameFit(&a->frame, a->tabs.shown->vt);
    MainStartupMark(STARTUP_STATE);
    VtFeedText(a->tabs.shown->vt, PlatformDiagnosticsTake());
    a->presenter.force = true;
    a->need_draw = true;
    a->need_layout = true;
    a->running = true;
    return MainShow(a);
}

/* The rest of the memory goes with the process. */
static void
MainClose(main_app *a)
{
    for (int i = 0; i < a->tabs.count; i++) {
        TabNamed(&a->window, a->tabs.list[i], true); /* Its thread uses the window. */
    }
    PlatformWindowClose(&a->window);
    TabsClose(&a->tabs);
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
